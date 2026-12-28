// SPDX-License-Identifier: MIT
#include <FlowGraphExtensions/Project.hpp>
#include <FlowGraph/Runtime.hpp>
#include "FileIo.hpp"
#include <algorithm>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace fg::extensions {
namespace fs = std::filesystem;
namespace {
struct Bundle { const char* id; const char* module; };
constexpr Bundle standard[] = {
    {"flowgraph.filesystem", "FileSystem"},
    {"flowgraph.graphics", "Graphics"}
};
}

// Resolve the executable itself even for PATH and symlink launches. Never
// discover automatic native code relative to a project's working directory.
std::string applicationPluginPath() {
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    const auto n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (!n || n >= buffer.size()) throw std::runtime_error("Cannot locate the application.");
    buffer.resize(n);
    const fs::path exe(buffer);
#elif defined(__APPLE__)
    std::uint32_t n = 0;
    _NSGetExecutablePath(nullptr, &n);
    std::vector<char> buffer(n);
    if (_NSGetExecutablePath(buffer.data(), &n)) throw std::runtime_error("Cannot locate the application.");
    const auto exe = fs::canonical(buffer.data());
#else
    const auto exe = fs::read_symlink("/proc/self/exe");
#endif
    return file::utf8(exe.parent_path() / "plugins");
}

bool bundledId(std::string_view id) {
    return std::ranges::any_of(standard, [id](const Bundle& item) { return id == item.id; });
}

Packages bundledPackages(const std::string& pluginDirectory) {
    Packages packages;
    if (pluginDirectory.empty()) return packages;
    for (auto [id, module] : standard) {
        const auto directory = file::path(pluginDirectory) / id;
        if (!fs::exists(directory)) continue;
        auto manifest = Manifest::inspect(directory);
        if (manifest.id != id || fs::path(manifest.runtime).stem() != module)
            throw std::runtime_error("Unexpected provider for " + std::string(id));
        if (auto reason = manifest.incompatibility(Host::current()); !reason.empty())
            throw std::runtime_error(reason);
        packages.push_back({std::move(manifest), fs::canonical(directory), PackageOrigin::Bundled});
    }
    return packages;
}

void loadApplicationPlugins(Runtime& runtime, const std::string& pluginDirectory,
                            const Packages& packages, std::vector<std::string>& errors) {
    loadModules(runtime, packages);
    if (pluginDirectory.empty()) return;
    // Old installations and incremental build trees may still contain flat
    // copies. Never register those alongside the packaged provider.
    const auto dir = file::path(pluginDirectory);
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file()) continue;
        const auto& path = entry.path();
        if (path.extension() != ".dll" && path.extension() != ".so" && path.extension() != ".dylib") continue;
        const auto name = file::utf8(path.stem());
        if (std::ranges::any_of(packages, [&](const auto& p) {
                return p.origin == PackageOrigin::Bundled && p.provides(name);
            })) continue;
        std::string error;
        if (!runtime.loadPlugin(file::utf8(path), &error)) errors.push_back(std::move(error));
    }
}
} // namespace fg::extensions
