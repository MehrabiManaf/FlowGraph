// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraphExtensions/Project.hpp>
#include <algorithm>
#include <stdexcept>

namespace fg::extensions {
struct ProjectDependency {
    std::string id;
    std::optional<ExtensionRequirement> direct;
    std::optional<Package> package;
    std::string problem;
};

struct ProjectStatus {
    std::vector<ProjectDependency> entries;
    std::string problem;
};

// Report the same selection a normal open would make. When the full set can't
// resolve, identify individual missing builds without activating any modules.
inline ProjectStatus inspectProject(const Requirements& requirements, const Packages& candidates, const Host& host) {
    ProjectStatus status;
    Packages selected;
    try {
        selected = resolve(requirements, candidates, host);
    } catch (const std::exception& e) {
        status.problem = e.what();
    }
    for (const auto& req : requirements) {
        ProjectDependency row{req.id, req, {}, {}};
        const auto find = [&](const Packages& packages) {
            for (const auto& package : packages)
                if (package.manifest.id == req.id) row.package = package;
        };
        if (status.problem.empty()) find(selected);
        else if (requirements.size() <= 256) {
            try { find(resolve({req}, candidates, host)); }
            catch (const std::exception& e) { row.problem = e.what(); }
        }
        status.entries.push_back(std::move(row));
    }
    for (auto& package : selected) {
        const auto& id = package.manifest.id;
        if (std::ranges::find(requirements, id, &ExtensionRequirement::id) == requirements.end())
            status.entries.push_back({id, {}, std::move(package), {}});
    }
    return status;
}
} // namespace fg::extensions
