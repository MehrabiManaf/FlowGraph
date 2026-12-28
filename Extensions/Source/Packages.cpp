// SPDX-License-Identifier: MIT
#include <FlowGraphExtensions/Project.hpp>
#include <FlowGraph/Runtime.hpp>
#include "FileIo.hpp"
#include <algorithm>
#include <cstdlib>
#include <map>
#include <stdexcept>

namespace fg::extensions {
namespace fs = std::filesystem;

bool Package::provides(const std::string& source) const {
    return !source.empty() && (fs::path(manifest.runtime).stem() == source ||
                               (!manifest.gui.empty() && fs::path(manifest.gui).stem() == source));
}

Packages projectPackages(const Script& script, const std::string& trustedPaths) {
    if (script.extensions.empty()) return {};
#ifdef _WIN32
    constexpr char separator = ';';
#else
    constexpr char separator = ':';
#endif
    Packages available;
    std::set<fs::path> seen;
    std::string errors;
    for (size_t start = 0; start < trustedPaths.size();) {
        auto end = trustedPaths.find(separator, start);
        if (end == std::string::npos) end = trustedPaths.size();
        auto path = file::path(trustedPaths.substr(start, end - start));
        start = end + 1;
        if (path.empty()) continue;
        try {
            if (!path.is_absolute()) throw std::runtime_error("expected an absolute extension directory");
            path = fs::canonical(path);
            if (seen.insert(path).second) available.push_back({Manifest::inspect(path), path});
        } catch (const std::exception& e) {
            errors += "\n" + file::utf8(path) + ": " + e.what();
        }
    }
    try {
        return resolve(script.extensions, available, Host::current());
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string(e.what()) + errors);
    }
}

Packages projectPackages(const Script& script) {
    if (script.extensions.empty()) return {};
#ifdef _WIN32
    wchar_t* value = nullptr;
    std::size_t length = 0;
    _wdupenv_s(&value, &length, L"FLOW_EXTENSION_PATH");
    const auto paths = value ? file::utf8(fs::path(value)) : std::string{};
    std::free(value);
    return projectPackages(script, paths);
#else
    const auto* paths = std::getenv("FLOW_EXTENSION_PATH");
    return projectPackages(script, paths ? paths : "");
#endif
}

void loadModules(Runtime& runtime, const Packages& selected, bool gui) {
    // Module stems are registry source IDs. Reject collisions before registration.
    std::map<std::string, fs::path> providers;
    for (std::size_t i = 0; i < runtime.loadedPlugins().size(); ++i)
        providers.emplace(runtime.loadedPlugins()[i], file::path(runtime.loadedPluginFiles()[i]));
    std::vector<fs::path> files;
    for (const auto& package : selected) {
        const auto& module = gui ? package.manifest.gui : package.manifest.runtime;
        if (module.empty()) continue;
        const auto path = fs::canonical(package.directory / module);
        const auto name = file::utf8(path.stem());
        const auto [found, fresh] = providers.emplace(name, path);
        if (fresh) files.push_back(path);
        else if (path != found->second) throw std::runtime_error("Conflicting extension module: " + name);
    }
    for (const auto& path : files) {
        std::string error;
        if (!runtime.loadPlugin(file::utf8(path), &error)) throw std::runtime_error(error);
    }
}
void activate(Runtime& runtime, const Script& script, Packages& active, bool includeGui) {
    auto selected = projectPackages(script);
    for (const auto& package : selected) {
        for (const auto& loaded : active) {
            if (package.manifest.id == loaded.manifest.id && package.directory != loaded.directory)
                throw std::runtime_error("Another build of " + package.manifest.id + " is loaded. Reopen the project to switch versions.");
        }
    }
    loadModules(runtime, selected);
    if (includeGui) loadModules(runtime, selected, true);
    for (auto& package : selected)
        if (std::ranges::none_of(active, [&](const auto& p) { return p.directory == package.directory; }))
            active.push_back(std::move(package));
}
} // namespace fg::extensions
