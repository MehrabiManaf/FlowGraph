// SPDX-License-Identifier: MIT
#include <FlowGraphExtensions/Project.hpp>
#include <FlowGraph/Registry.hpp>
#include <FlowGraph/TypeExpr.hpp>
#include <algorithm>
#include <map>
#include <stdexcept>
#include <tuple>

namespace fg::extensions {
namespace {
using Selection = std::map<std::string, const Package*>;
using Constraints = std::map<std::string, VersionRange>;

std::optional<VersionRange> intersect(VersionRange a, VersionRange b) {
    if (!a.before) return b.contains(a.minimum) ? std::optional(a) : std::nullopt;
    if (!b.before) return a.contains(b.minimum) ? std::optional(b) : std::nullopt;
    const auto lower = std::max(a.minimum, b.minimum);
    const auto upper = std::min(*a.before, *b.before);
    if (lower >= upper) return std::nullopt;
    return VersionRange{lower, upper};
}

VersionRange requirement(const ExtensionRequirement& entry) {
    validateId(entry.id);
    const auto range = VersionRange::parse(entry.version);
    if (!entry.resolved.empty() && !range.contains(Version::parse(entry.resolved)))
        throw std::invalid_argument(entry.id + " recorded version " + entry.resolved + " is outside " + entry.version);
    return range;
}

// Try recorded versions first, then local alternatives before downloads. A later
// dependency may narrow a constraint on an earlier choice, requiring a retry.
struct Solver {
    const Packages& available;
    const Host& host;
    std::map<std::string, Version> preferred;
    Selection chosen;
    std::vector<const Package*> order;
    std::string error;
    unsigned attempts = 0;

    bool visit(const Package* package, std::set<std::string>& visiting) {
        if (std::ranges::find(order, package) != order.end()) return true;
        const auto& manifest = package->manifest;
        if (!visiting.insert(manifest.id).second) {
            error = "Extension dependency cycle at " + manifest.id;
            return false;
        }
        for (const auto& dep : manifest.dependencies)
            if (!visit(chosen.at(dep.id), visiting)) return false;
        visiting.erase(manifest.id);
        order.push_back(package);
        return true;
    }

    bool solve(const Constraints& limits) {
        if (++attempts > 10000 || limits.size() > 256)
            throw std::runtime_error("Extension dependency search is too large");
        auto next = std::ranges::find_if(limits, [&](const auto& entry) { return !chosen.contains(entry.first); });
        if (next == limits.end()) {
            order.clear();
            std::set<std::string> visiting;
            for (const auto& [id, package] : chosen)
                if (!visit(package, visiting)) return false;
            return true;
        }
        const auto& [id, range] = *next;
        std::vector<const Package*> candidates;
        std::string rejected;
        for (const auto& package : available) {
            const auto& m = package.manifest;
            if (m.id != id || !range.contains(m.version)) continue;
            auto reason = m.incompatibility(host);
            if (reason.empty()) candidates.push_back(&package);
            else rejected = std::move(reason);
        }
        if (candidates.empty()) {
            error = "Missing compatible extension " + id + " " + range.str();
            if (!rejected.empty()) error += " (" + rejected + ")";
            return false;
        }
        std::set<Version> versions;
        for (const auto* candidate : candidates)
            if (!versions.insert(candidate->manifest.version).second)
                throw std::runtime_error("Duplicate package for " + id + " " + candidate->manifest.version.str());
        auto rank = [&](const Package* p) {
            const auto version = p->manifest.version;
            auto pin = preferred.find(id);
            return std::tuple{pin != preferred.end() && pin->second == version,
                              p->origin != PackageOrigin::Catalog, version};
        };
        std::ranges::sort(candidates, std::greater<>(), rank);
        for (const auto* candidate : candidates) {
            auto narrowed = limits;
            bool valid = true;
            for (const auto& dep : candidate->manifest.dependencies) {
                auto [it, fresh] = narrowed.emplace(dep.id, dep.version);
                if (fresh) continue;
                const auto common = intersect(it->second, dep.version);
                if (!common) {
                    error = "Conflicting requirements for " + dep.id + " (" + it->second.str() +
                            " and " + dep.version.str() + " from " + id + ")";
                    valid = false;
                    break;
                }
                it->second = *common;
                if (auto used = chosen.find(dep.id); used != chosen.end() &&
                    !common->contains(used->second->manifest.version)) {
                    error = id + " requires " + dep.id + " " + common->str();
                    valid = false;
                    break;
                }
            }
            if (!valid) continue;
            chosen.emplace(id, candidate);
            if (solve(narrowed)) return true;
            chosen.erase(id);
        }
        return false;
    }
};
} // namespace

Packages resolve(const Requirements& requested, const Packages& available, const Host& host) {
    Solver solver{available, host, {}, {}, {}, {}, 0};
    Constraints limits;
    for (const auto& entry : requested) {
        if (!limits.emplace(entry.id, requirement(entry)).second)
            throw std::invalid_argument("Duplicate requirement for " + entry.id);
        if (!entry.resolved.empty()) solver.preferred.emplace(entry.id, Version::parse(entry.resolved));
    }
    if (!solver.solve(limits)) throw std::runtime_error(solver.error);
    Packages result;
    for (const auto* package : solver.order) result.push_back(*package);
    return result;
}

Requirements mergeRequirements(Requirements current, const Requirements& added) {
    for (const auto& entry : added) {
        const auto range = requirement(entry);
        auto old = std::ranges::find(current, entry.id, &ExtensionRequirement::id);
        if (old == current.end()) {
            current.push_back(entry);
            continue;
        }
        auto common = intersect(requirement(*old), range);
        if (!common) throw std::runtime_error("Conflicting requirements for " + entry.id);
        if (old->version != entry.version) old->version = common->str();
        if (!old->resolved.empty() && !common->contains(Version::parse(old->resolved))) old->resolved.clear();
        if (old->resolved.empty() && !entry.resolved.empty() && common->contains(Version::parse(entry.resolved)))
            old->resolved = entry.resolved;
        old->inferred = old->inferred && entry.inferred;
    }
    return current;
}

void updateRequirements(Script& script, const Registry& registry, const Packages& selected,
                        const std::set<std::string>& controlProviders, bool preserveRecorded) {
    if (selected.empty()) return;
    std::set<std::string> sources;
    auto type = [&](auto&& self, const TypeExpr& expr) -> void {
        if (const auto* t = registry.findType(expr.name)) sources.insert(t->source);
        for (const auto& arg : expr.args) self(self, arg);
    };
    auto declarations = [&](const auto& items) {
        for (const auto& item : items) type(type, TypeExpr::parse(item.type));
    };
    declarations(script.variables);
    for (const auto& structure : script.structs) declarations(structure.fields);
    for (const auto& graph : script.graphs) {
        declarations(graph.inputs);
        declarations(graph.outputs);
        declarations(graph.locals);
        for (const auto& node : graph.nodes) {
            if (const auto* def = registry.findNode(node.def)) sources.insert(def->source);
            for (const auto& [key, argument] : node.typeArgs) type(type, TypeExpr::parse(argument));
            declarations(node.inputs);
            declarations(node.outputs);
        }
    }
    for (const auto& package : selected) {
        const auto& m = package.manifest;
        auto entry = std::ranges::find(script.extensions, m.id, &ExtensionRequirement::id);
        if (preserveRecorded && entry != script.extensions.end()) continue;
        const bool used = controlProviders.contains(m.id) ||
            std::ranges::any_of(sources, [&](const auto& source) { return package.provides(source); });
        if (entry == script.extensions.end()) {
            if (used) script.extensions.push_back({m.id, "^" + m.version.str(), m.version.str(), true});
        } else if (!used && entry->inferred) {
            script.extensions.erase(entry);
        } else if (requirement(*entry).contains(m.version)) {
            entry->resolved = m.version.str();
        }
    }
}
} // namespace fg::extensions
