// SPDX-License-Identifier: MIT
#include <FlowGraphExtensions/Store.hpp>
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

static void discover(const std::string& trustedPaths, Packages& available, std::string& errors) {
#ifdef _WIN32
    constexpr char separator = ';';
#else
    constexpr char separator = ':';
#endif
    std::set<fs::path> seen;
    for (const auto& package : available) seen.insert(package.directory);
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
}

static Packages selectPackages(const Requirements& requested, const Packages& available, const std::string& errors) {
    try {
        return resolve(requested, available, Host::current());
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string(e.what()) + errors);
    }
}

Packages projectPackages(const Script& script, const std::string& trustedPaths) {
    if (script.extensions.empty()) return {};
    Packages available;
    std::string errors;
    discover(trustedPaths, available, errors);
    return selectPackages(script.extensions, available, errors);
}

static void discoverApplication(Packages& available, std::string& errors) {
    try {
        auto local = installed(extensionHome(), &errors);
        for (auto& package : local) available.push_back(std::move(package));
    }
    catch (const std::exception& e) { errors += std::string("\n") + e.what(); }
#ifdef _WIN32
    wchar_t* value = nullptr;
    std::size_t length = 0;
    _wdupenv_s(&value, &length, L"FLOW_EXTENSION_PATH");
    const auto paths = value ? file::utf8(fs::path(value)) : std::string{};
    std::free(value);
#else
    const auto* value = std::getenv("FLOW_EXTENSION_PATH");
    const auto paths = value ? value : "";
#endif
    discover(paths, available, errors);
    // Environment and user packages cannot replace the application's providers.
    std::erase_if(available, [](const auto& p) {
        return p.origin != PackageOrigin::Bundled && bundledId(p.manifest.id);
    });
}

Packages applicationCandidates(const std::string& pluginDirectory) {
    auto available = bundledPackages(pluginDirectory);
    std::string errors;
    discoverApplication(available, errors);
    return available;
}

static Packages resolveProject(const Script& script, Packages available, bool includeDefaults = true) {
    if (script.extensions.empty()) return available;
    auto requirements = script.extensions;
    if (includeDefaults) {
        for (const auto& package : available) {
            const auto& m = package.manifest;
            if (std::ranges::find(requirements, m.id, &ExtensionRequirement::id) == requirements.end())
                requirements.push_back({m.id, m.version.str(), {}, false});
        }
    }
    std::string errors;
    discoverApplication(available, errors);
    return selectPackages(requirements, available, errors);
}

Packages projectPackages(const Script& script) {
    if (script.extensions.empty()) return {};
    return resolveProject(script, bundledPackages(applicationPluginPath()), false);
}

Packages applicationPackages(const std::string& pluginDirectory, const Script& script) {
    return resolveProject(script, bundledPackages(pluginDirectory));
}

void loadModules(Runtime& runtime, const Packages& selected, bool gui) {
    // Module stems are registry source IDs. Reject collisions before registration.
    std::map<std::string, fs::path> providers;
    for (std::size_t i = 0; i < runtime.loadedPlugins().size(); ++i)
        providers.emplace(runtime.loadedPlugins()[i], file::path(runtime.loadedPluginFiles()[i]));
    std::vector<fs::path> files;
    for (const auto& package : selected) {
        if (package.origin == PackageOrigin::Catalog)
            throw std::runtime_error("Extension must be installed before loading: " + package.manifest.id);
        const auto& module = gui ? package.manifest.gui : package.manifest.runtime;
        if (module.empty()) continue;
        const auto path = fs::canonical(package.directory / module);
        const auto name = file::utf8(path.stem());
        const auto [found, fresh] = providers.emplace(name, path);
        if (fresh) {
            if (package.origin == PackageOrigin::Installed)
                runtime.retainPluginResource(packageLease(package.directory, false));
            files.push_back(path);
        }
        else if (path != found->second) throw std::runtime_error("Conflicting extension module: " + name);
    }
    for (const auto& path : files) {
        std::string error;
        if (!runtime.loadPlugin(file::utf8(path), &error)) throw std::runtime_error(error);
    }
}
void activate(Runtime& runtime, const Script& script, Packages& active, bool includeGui) {
    Packages defaults;
    for (const auto& package : active)
        if (package.origin == PackageOrigin::Bundled) defaults.push_back(package);
    auto selected = resolveProject(script, std::move(defaults));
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
