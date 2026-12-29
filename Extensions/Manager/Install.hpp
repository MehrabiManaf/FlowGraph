// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraphExtensions/Store.hpp>

namespace fg::extensions {
struct ArchiveInfo {
    Manifest manifest;
    std::string sha256;
    std::uint64_t unpackedBytes = 0;
    std::uint64_t archiveBytes = 0;
    std::string manifestJson;
};

ArchiveInfo inspectArchive(const std::filesystem::path& archive);
struct CatalogRelease;
void auditArchive(const std::filesystem::path& archive, const CatalogRelease& expected);
// Installation rechecks the digest of the bytes the user approved before extraction.
Package install(const std::filesystem::path& archive, const std::string& approvedSha256, const std::filesystem::path& root);
void uninstall(const Package& package, const std::filesystem::path& root);
} // namespace fg::extensions
