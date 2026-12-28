// SPDX-License-Identifier: MIT
#include <FlowGraphExtensions/Manifest.hpp>
#include <FlowGraph/Json.hpp>
#include <FlowGraph/Plugin.hpp>
#include <algorithm>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>

namespace fg::extensions {
namespace fs = std::filesystem;
namespace {
constexpr std::size_t maxManifest = 256 * 1024;

[[noreturn]] void invalid(const std::string& message) {
    throw std::invalid_argument("extension.json: " + message);
}

void fields(const Json& object, const std::string& context, std::initializer_list<std::string_view> allowed) {
    if (!object.isObject()) invalid(context + " must be an object");
    std::set<std::string_view> seen;
    for (const auto& [key, value] : object.members()) {
        if (std::find(allowed.begin(), allowed.end(), key) == allowed.end()) invalid(context + " has unknown field " + key);
        if (!seen.insert(key).second) invalid(context + " has duplicate field " + key);
    }
}

std::string text(const Json& value, const std::string& field) {
    const auto& s = value.asString();
    if (s.find_first_not_of(' ') == s.npos || std::ranges::any_of(s, [](unsigned char c) { return c < 32; }))
        invalid(field + " must be a non-empty string without control characters");
    return s;
}

std::uint32_t positive(const Json& value, const char* field) {
    if (!value.isInt() || value.asInt() <= 0 || value.asInt() > std::numeric_limits<std::uint32_t>::max())
        invalid(std::string(field) + " must be a positive integer");
    return static_cast<std::uint32_t>(value.asInt());
}

bool lower(char c) { return c >= 'a' && c <= 'z'; }
bool digit(char c) { return c >= '0' && c <= '9'; }

std::string idOf(const Json& value) {
    const auto id = text(value, "id");
    validateId(id);
    return id;
}
} // namespace

void validateId(std::string_view id) {
    bool first = true;
    if (id.size() > 128 || id.find('.') == id.npos) throw std::invalid_argument("expected a qualified extension id such as flowgraph.media");
    for (const char c : id) {
        if (first ? !lower(c) : !(lower(c) || digit(c) || c == '-' || c == '.'))
            throw std::invalid_argument("invalid extension id " + std::string(id));
        first = c == '.';
    }
    if (first) throw std::invalid_argument("empty extension id component");
}

namespace {
// Restrict names used to locate a module or resource to portable path components.
void checkPath(std::string_view path, const std::string& field) {
    for (;;) {
        const auto slash = path.find('/');
        const auto part = path.substr(0, slash);
        if (part.empty() || part.front() == '.' || part.back() == '.') invalid("invalid path in " + field);
        std::string stem;
        for (char c : part) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            if (!lower(c) && !digit(c) && c != '_' && c != '-' && c != '.') invalid("invalid path in " + field);
            stem += c;
        }
        stem = stem.substr(0, stem.find('.'));
        if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
            (stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) && digit(stem[3])))
            invalid("reserved filename in " + field);
        if (slash == path.npos) return;
        path.remove_prefix(slash + 1);
    }
}

std::vector<std::string> list(const Json& root, const char* key) {
    std::vector<std::string> result;
    if (!root.has(key)) return result;
    if (!root[key].isArray()) invalid(std::string(key) + " must be an array");
    std::set<std::string> seen;
    for (const auto& entry : root[key].items()) {
        auto name = text(entry, key);
        if (!seen.insert(name).second) invalid("duplicate entry in " + std::string(key));
        result.push_back(std::move(name));
    }
    return result;
}

fs::path fileIn(const fs::path& directory, const std::string& relative) {
    auto file = directory;
    for (const auto& part : fs::path(relative)) {
        file /= part;
        if (fs::is_symlink(fs::symlink_status(file))) invalid("symbolic link in " + relative);
    }
    if (!fs::is_regular_file(file)) invalid("missing file " + relative);
    return file;
}
} // namespace

void validatePackagePath(std::string_view path) {
    checkPath(path, "archive entry");
}

Manifest Manifest::parse(const std::string& json) {
    if (json.size() > maxManifest) invalid("manifest exceeds 256 KiB");
    const auto root = Json::parse(json);
    fields(root, "manifest", {"schemaVersion", "id", "name", "publisher", "version", "description", "category",
                              "icon", "compatibility", "modules", "controls", "capabilities", "dependencies"});
    if (positive(root["schemaVersion"], "schemaVersion") != 1) invalid("unsupported schemaVersion");
    Manifest result{};
    result.id = idOf(root["id"]);
    result.name = text(root["name"], "name");
    result.publisher = text(root["publisher"], "publisher");
    result.version = Version::parse(text(root["version"], "version"));
    if (root.has("description")) result.description = text(root["description"], "description");
    if (root.has("category")) result.category = text(root["category"], "category");
    if (root.has("icon")) {
        result.icon = text(root["icon"], "icon");
        checkPath(result.icon, "icon");
    }
    const auto& target = root["compatibility"];
    fields(target, "compatibility", {"flowgraph", "pluginAbi", "platform", "architecture"});
    result.flowgraph = VersionRange::parse(text(target["flowgraph"], "flowgraph"));
    result.pluginAbi = positive(target["pluginAbi"], "pluginAbi");
    result.platform = text(target["platform"], "platform");
    result.architecture = text(target["architecture"], "architecture");
    if (result.architecture != "x64" && result.architecture != "arm64") invalid("unsupported architecture");
    std::string suffix;
    if (result.platform == "windows") suffix = ".dll";
    else if (result.platform == "linux") suffix = ".so";
    else if (result.platform == "macos") suffix = ".dylib";
    else invalid("unsupported platform");

    const auto& modules = root["modules"];
    fields(modules, "modules", {"runtime", "gui"});
    const auto module = [&](const char* key, std::string_view folder) {
        auto path = text(modules[key], key);
        checkPath(path, key);
        if (!path.starts_with(folder) || !path.ends_with(suffix))
            invalid(std::string(key) + " must be a " + suffix + " under " + std::string(folder));
        return path;
    };
    result.runtime = module("runtime", "runtime/");
    if (modules.has("gui")) result.gui = module("gui", "controls/");
    result.controls = list(root, "controls");
    for (const auto& control : result.controls) {
        checkPath(control, "controls");
        if (!control.starts_with("controls/") || !control.ends_with(".flowui")) invalid("expected controls/*.flowui");
    }
    result.capabilities = list(root, "capabilities");
    if (root.has("dependencies") && !root["dependencies"].isArray()) invalid("dependencies must be an array");
    std::set<std::string> ids;
    for (const auto& dep : root["dependencies"].items()) {
        fields(dep, "dependency", {"id", "version"});
        auto id = idOf(dep["id"]);
        if (id == result.id) invalid("an extension cannot depend on itself");
        if (!ids.insert(id).second) invalid("duplicate dependency " + id);
        result.dependencies.push_back({std::move(id), VersionRange::parse(text(dep["version"], "dependency version"))});
    }
    return result;
}

Manifest Manifest::inspect(const fs::path& directory) {
    const auto file = fileIn(directory, "extension.json");
    const auto size = fs::file_size(file);
    if (size > maxManifest) invalid("manifest exceeds 256 KiB");
    std::ifstream input(file, std::ios::binary);
    std::string data(static_cast<std::size_t>(size), '\0');
    if (!input.read(data.data(), static_cast<std::streamsize>(size))) invalid("cannot read manifest");
    auto manifest = parse(data);
    fileIn(directory, manifest.runtime);
    if (!manifest.gui.empty()) fileIn(directory, manifest.gui);
    if (!manifest.icon.empty()) fileIn(directory, manifest.icon);
    for (const auto& control : manifest.controls) fileIn(directory, control);
    return manifest;
}

Host Host::current() {
    Host host{Version::parse(FG_VERSION), FG_PLUGIN_ABI_VERSION, "unknown", "unknown"};
#if defined(_WIN32)
    host.platform = "windows";
#elif defined(__linux__)
    host.platform = "linux";
#elif defined(__APPLE__)
    host.platform = "macos";
#endif
#if defined(_M_X64) || defined(__x86_64__)
    host.architecture = "x64";
#elif defined(_M_ARM64) || defined(__aarch64__)
    host.architecture = "arm64";
#endif
    return host;
}

std::string Manifest::incompatibility(const Host& host) const {
    if (host.platform != platform) return id + " requires " + platform + ", host is " + host.platform;
    if (host.architecture != architecture) return id + " requires " + architecture + ", host is " + host.architecture;
    if (!flowgraph.contains(host.flowgraph)) return id + " requires FlowGraph " + flowgraph.str() + ", host is " + host.flowgraph.str();
    if (host.pluginAbi != pluginAbi)
        return id + " requires plugin ABI " + std::to_string(pluginAbi) + ", host is " + std::to_string(host.pluginAbi);
    return {};
}

} // namespace fg::extensions
