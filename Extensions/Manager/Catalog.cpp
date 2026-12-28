// SPDX-License-Identifier: MIT
#include "Catalog.hpp"
#include "Install.hpp"
#include <FlowGraph/Json.hpp>
#include <optional/monocypher-ed25519.h>
#include <picosha2.h>
#include <algorithm>
#include <chrono>
#include <map>
#include <stdexcept>
#include <tuple>

namespace fg::extensions {
namespace {
void require(bool condition, const std::string& error) {
    if (!condition) throw std::runtime_error("Extension catalog: " + error);
}

void fields(const Json& object, std::initializer_list<std::string_view> allowed) {
    require(object.isObject(), "expected object");
    std::set<std::string_view> seen;
    for (const auto& field : object.members()) {
        require(std::ranges::find(allowed, field.first) != allowed.end(), "unknown field " + field.first);
        require(seen.insert(field.first).second, "duplicate field " + field.first);
    }
}

std::int64_t positive(const Json& object, const char* key) {
    const auto& value = object[key];
    require(value.isInt() && value.asInt() > 0, std::string("invalid ") + key);
    return value.asInt();
}

// Construct a GitHub release URL from portable components. A project cannot
// supply a URL, host, query string or path to a native download.
std::string releaseUrl(const Json& release) {
    const auto& repo = release["repository"].asString();
    const auto& tag = release["tag"].asString();
    const auto& asset = release["asset"].asString();
    validatePackagePath(repo);
    validatePackagePath(tag);
    validatePackagePath(asset);
    require(std::ranges::count(repo, '/') == 1 && tag.find('/') == tag.npos &&
            asset.find('/') == asset.npos && asset.ends_with(".fgext"), "invalid release location");
    return "https://github.com/" + repo + "/releases/download/" + tag + "/" + asset;
}

using BuildKey = std::tuple<std::string, Version, std::string, std::string, std::uint32_t>;
BuildKey buildKey(const Manifest& m) {
    return {m.id, m.version, m.platform, m.architecture, m.pluginAbi};
}
} // namespace

std::string Catalog::prepare(const std::string& recipe, const std::filesystem::path& assetDirectory) {
    require(recipe.size() <= maxBytes, "recipe too large");
    auto root = Json::parse(recipe);
    auto& releases = root["releases"];
    require(releases.isArray() && releases.size() <= 4096, "invalid releases array");
    std::size_t entryBytes = 0;
    for (auto& entry : releases.items()) {
        fields(entry, {"repository", "tag", "asset", "license", "notes"});
        releaseUrl(entry);
        const auto path = assetDirectory / entry["asset"].asString();
        require(!std::filesystem::is_symlink(path), "expected archive file");
        const auto info = inspectArchive(path);
        entry.set("bytes", info.archiveBytes);
        entry.set("sha256", info.sha256);
        entry.set("manifest", Json::parse(info.manifestJson));
        entryBytes += entry.dump(0).size();
        require(entryBytes <= maxBytes, "generated catalog too large");
    }
    auto json = root.dump(0);
    require(json.size() <= maxBytes, "generated catalog too large");
    parse(json, 0);
    return json;
}

void Catalog::checkExpiry() const {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    require(expires_ > std::chrono::duration_cast<std::chrono::seconds>(now).count(), "expired");
}

Catalog Catalog::verify(const std::string& json, std::span<const std::uint8_t> signature,
                        std::span<const std::uint8_t> publicKey, std::int64_t minimumSequence) {
    require(!json.empty() && json.size() <= maxBytes, "invalid document size");
    require(publicKey.size() == 32 && std::ranges::any_of(publicKey, [](auto b) { return b != 0; }),
            "missing or invalid trusted public key");
    require(signature.size() == 64 && crypto_ed25519_check(signature.data(), publicKey.data(),
                reinterpret_cast<const std::uint8_t*>(json.data()), json.size()) == 0, "invalid signature");
    auto result = parse(json, minimumSequence);
    result.digest_ = picosha2::hash256_hex_string(json);
    return result;
}

Catalog Catalog::parse(const std::string& json, std::int64_t minimumSequence) {
    const auto root = Json::parse(json);
    fields(root, {"schemaVersion", "sequence", "expires", "releases"});
    require(positive(root, "schemaVersion") == 1, "unsupported schema");
    Catalog result;
    result.sequence_ = positive(root, "sequence");
    require(result.sequence_ >= minimumSequence, "older than the last accepted catalog");
    result.expires_ = positive(root, "expires");
    result.checkExpiry();
    const auto& releases = root["releases"];
    require(releases.isArray() && releases.size() <= 4096, "invalid releases array");
    std::set<BuildKey> builds;
    std::set<std::string> urls;
    for (const auto& entry : releases.items()) {
        fields(entry, {"repository", "tag", "asset", "sha256", "bytes", "license", "notes", "manifest"});
        CatalogRelease release{};
        release.url = releaseUrl(entry);
        release.bytes = static_cast<std::uint64_t>(positive(entry, "bytes"));
        require(release.bytes <= 512 * 1024 * 1024, "archive too large");
        release.sha256 = entry["sha256"].asString();
        require(release.sha256.size() == 64 && release.sha256.find_first_not_of("0123456789abcdef") == std::string::npos,
                "invalid SHA-256");
        release.license = entry["license"].asString();
        require(!release.license.empty() && release.license.size() <= 256, "invalid license");
        require(!entry.has("notes") || entry["notes"].isString(), "invalid notes");
        release.notes = entry["notes"].asString();
        release.manifest = Manifest::parse(entry["manifest"].dump(0));
        require(!bundledId(release.manifest.id), "reserved bundled extension ID");
        require(builds.insert(buildKey(release.manifest)).second, "duplicate build");
        require(urls.insert(release.url).second, "duplicate asset URL");
        result.releases_.push_back(std::move(release));
    }
    return result;
}

std::vector<std::size_t> Catalog::offers(const Packages& local, const Host& host, bool updates) const {
    checkExpiry();
    std::map<std::string, Version> installed;
    for (const auto& p : local) {
        const auto& m = p.manifest;
        if (!m.incompatibility(host).empty()) continue;
        auto [it, added] = installed.emplace(m.id, m.version);
        if (!added) it->second = std::max(it->second, m.version);
    }
    std::map<std::string, std::size_t> latest;
    for (std::size_t i = 0; i < releases_.size(); ++i) {
        const auto& m = releases_[i].manifest;
        if (!m.incompatibility(host).empty()) continue;
        const auto found = installed.find(m.id);
        if (updates != (found != installed.end()) || (updates && m.version <= found->second)) continue;
        auto [it, added] = latest.emplace(m.id, i);
        if (!added && m.version > releases_[it->second].manifest.version) it->second = i;
    }
    std::vector<std::size_t> result;
    for (const auto& entry : latest) result.push_back(entry.second);
    return result;
}

std::vector<std::size_t> Catalog::downloads(const Requirements& requested, const Packages& local,
                                            const Host& host) const {
    checkExpiry();
    Packages available = local;
    std::set<BuildKey> present;
    for (const auto& p : local) present.insert(buildKey(p.manifest));
    std::map<std::pair<std::string, Version>, std::size_t> indices;
    for (std::size_t i = 0; i < releases_.size(); ++i) {
        const auto& m = releases_[i].manifest;
        if (!m.incompatibility(host).empty() || present.contains(buildKey(m))) continue;
        indices.emplace(std::pair{m.id, m.version}, i);
        available.push_back({m, {}, PackageOrigin::Catalog});
    }
    std::vector<std::size_t> plan;
    for (const auto& p : resolve(requested, available, host))
        if (p.origin == PackageOrigin::Catalog)
            plan.push_back(indices.at({p.manifest.id, p.manifest.version}));
    return plan;
}
} // namespace fg::extensions
