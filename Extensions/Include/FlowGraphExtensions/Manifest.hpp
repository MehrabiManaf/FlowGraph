// SPDX-License-Identifier: MIT
#pragma once

#include <compare>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fg::extensions {

void validateId(std::string_view id);
void validatePackagePath(std::string_view path);

struct Version {
    std::uint32_t major, minor, patch;
    auto operator<=>(const Version&) const = default;
    static Version parse(std::string_view text);
    std::string str() const;
};

struct VersionRange {
    Version minimum;
    std::optional<Version> before;  // absent for an exact version
    bool operator==(const VersionRange&) const = default;
    static VersionRange parse(std::string_view text);
    bool contains(Version version) const;
    std::string str() const;
};

struct Requirement {
    std::string id;
    VersionRange version;
    bool operator==(const Requirement&) const = default;
};

struct Host {
    Version flowgraph;
    std::uint32_t pluginAbi;
    std::string platform, architecture;
    static Host current();
};

struct Manifest {
    std::string id, name, publisher;
    Version version;
    std::string description, category, icon;
    VersionRange flowgraph;
    std::uint32_t pluginAbi;
    std::string platform, architecture;
    std::string runtime, gui;
    std::vector<std::string> controls, capabilities;
    std::vector<Requirement> dependencies;
    bool operator==(const Manifest&) const = default;

    // Parse metadata without accessing the filesystem. Throws on malformed or unsupported data.
    static Manifest parse(const std::string& json);
    // Validate a staged directory, including the existence of declared files.
    static Manifest inspect(const std::filesystem::path& directory);
    // Empty on a metadata match. Runtime::loadPlugin still checks the binary ABI.
    std::string incompatibility(const Host& host) const;
};

} // namespace fg::extensions
