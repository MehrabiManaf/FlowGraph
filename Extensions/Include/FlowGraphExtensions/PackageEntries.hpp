// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraphExtensions/Manifest.hpp>
#include <map>
#include <set>
#include <stdexcept>

namespace fg::extensions {
// Both the SDK and the installer must accept the same names, even when the
// build machine and the destination have different file system case rules.
class PackageEntries {
    static constexpr std::uint64_t MiB = 1024 * 1024;
    std::map<std::string, std::pair<std::string, bool>> paths;
    std::set<std::string> entries;
    std::uint64_t total = 0;
public:
    static constexpr std::uint64_t maxArchiveBytes = 512 * MiB;
    static constexpr unsigned maxEntries = 4096;

    void add(const std::string& name, bool directory, std::uint64_t bytes) {
        if (name.size() + (directory ? 1 : 0) > 240) throw std::runtime_error("Invalid archive filename.");
        validatePackagePath(name);
        if (!entries.insert(name).second) throw std::runtime_error("Duplicate archive entry: " + name);
        if (entries.size() > maxEntries) throw std::runtime_error("More than 4096 archive entries.");
        // Include implicit parent directories for file vs. directory collisions.
        for (auto slash = name.find('/');; slash = name.find('/', slash + 1)) {
            auto prefix = name.substr(0, slash);
            auto folded = prefix;
            for (auto& c : folded) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            const auto type = std::pair{prefix, directory || slash != name.npos};
            auto [it, added] = paths.emplace(folded, type);
            if (!added && it->second != type) throw std::runtime_error("Archive path collision: " + name);
            if (slash == name.npos) break;
        }
        if (bytes > 512 * MiB || total + bytes > 1024 * MiB)
            throw std::runtime_error("Extension exceeds the extraction size limit.");
        total += bytes;
    }

    std::uint64_t unpackedBytes() const { return total; }
};
} // namespace fg::extensions
