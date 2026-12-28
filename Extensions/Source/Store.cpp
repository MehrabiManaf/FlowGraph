// SPDX-License-Identifier: MIT
#include <FlowGraphExtensions/Store.hpp>
#include "FileIo.hpp"
#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace fg::extensions {
namespace fs = std::filesystem;
namespace {
#ifdef _WIN32
fs::path folder(const wchar_t* name) {
    wchar_t* value = nullptr;
    std::size_t n = 0;
    _wdupenv_s(&value, &n, name);
    std::unique_ptr<wchar_t, decltype(&std::free)> buffer(value, &std::free);
    return value ? fs::path(value) : fs::path{};
}
#else
fs::path folder(const char* name) {
    const auto* value = std::getenv(name);
    return value ? fs::path(value) : fs::path{};
}
#endif
}

fs::path extensionHome() {
#ifdef _WIN32
    auto root = folder(L"FLOW_EXTENSION_HOME");
    if (root.empty()) root = folder(L"LOCALAPPDATA") / "FlowGraph" / "Extensions";
#else
    auto root = folder("FLOW_EXTENSION_HOME");
    if (root.empty()) {
#ifdef __APPLE__
        root = folder("HOME") / "Library/Application Support/FlowGraph/Extensions";
#else
        auto data = folder("XDG_DATA_HOME");
        if (!data.is_absolute()) data = folder("HOME") / ".local/share";
        root = data / "FlowGraph/extensions";
#endif
    }
#endif
    if (!root.is_absolute()) throw std::runtime_error("Set FLOW_EXTENSION_HOME to an absolute directory.");
    return root.lexically_normal();
}

fs::path installPath(const fs::path& root, const Manifest& m) {
    if (!root.is_absolute()) throw std::invalid_argument("Expected an absolute extension store.");
    validateId(m.id);
    const auto name = "pkg-" + m.id + "-" + m.version.str() + "-" + m.platform + "-" + m.architecture +
                      "-abi" + std::to_string(m.pluginAbi);
    if (name.find_first_of("/\\") != name.npos) throw std::invalid_argument("Invalid extension target.");
    validatePackagePath(name);
    return root / name;
}

Packages installed(const fs::path& root, std::string* errors) {
    Packages found;
    if (!fs::exists(root)) return found;
    for (const auto& entry : fs::directory_iterator(root)) {
        const auto& dir = entry.path();
        if (!file::utf8(dir.filename()).starts_with("pkg-")) continue;
        try {
            if (!fs::is_directory(entry.symlink_status()) || fs::canonical(dir).parent_path() != fs::canonical(root))
                throw std::runtime_error("Invalid extension directory.");
            auto manifest = Manifest::inspect(dir);
            if (dir != installPath(root, manifest)) throw std::runtime_error("Package name does not match its manifest.");
            if (bundledId(manifest.id)) throw std::runtime_error("Reserved bundled extension ID.");
            found.push_back({std::move(manifest), fs::canonical(dir), PackageOrigin::Installed});
        } catch (const std::exception& e) {
            if (errors) *errors += "\n" + file::utf8(dir) + ": " + e.what();
        }
    }
    std::ranges::sort(found, [](const auto& a, const auto& b) {
        if (a.manifest.id != b.manifest.id) return a.manifest.id < b.manifest.id;
        return a.manifest.version > b.manifest.version;
    });
    return found;
}

std::shared_ptr<void> packageLease(const fs::path& directory, bool exclusive) {
    // Lock outside the directory so that a rename works on Windows too.
    const auto lock = directory.parent_path() / (".lock-" + file::utf8(directory.filename()));
#ifdef _WIN32
    auto handle = CreateFileW(lock.c_str(), GENERIC_READ, exclusive ? 0 : FILE_SHARE_READ, nullptr,
                              exclusive ? OPEN_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle != INVALID_HANDLE_VALUE)
        return {handle, [](void* value) { CloseHandle(value); }};
#else
    const auto fd = open(lock.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | (exclusive ? O_CREAT : 0), 0600);
    if (fd >= 0) {
        if (flock(fd, (exclusive ? LOCK_EX : LOCK_SH) | LOCK_NB) == 0)
            return {new int(fd), [](int* ptr) { close(*ptr); delete ptr; }};
        close(fd);
    }
#endif
    throw std::runtime_error("Extension is busy or inaccessible: " + file::utf8(directory.filename()));
}
} // namespace fg::extensions
