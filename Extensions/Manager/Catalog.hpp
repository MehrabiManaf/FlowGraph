// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraphExtensions/Project.hpp>
#include <span>

namespace fg::extensions {
struct CatalogRelease {
    Manifest manifest;
    std::string url, sha256, license, notes;
    std::uint64_t bytes;
};

// The trusted key comes from the host. Projects and the catalog supply no keys.
class Catalog {
public:
    static constexpr std::size_t maxBytes = 4 * 1024 * 1024;
    // Publisher tooling only. Returns the exact bytes to sign, never an accepted catalog.
    static std::string prepare(const std::string& recipe, const std::filesystem::path& assetDirectory);
    static Catalog verify(const std::string& json, std::span<const std::uint8_t> signature,
                          std::span<const std::uint8_t> publicKey, std::int64_t minimumSequence = 0);
    // Publishers may renew an expired catalog. Never return it to a consumer.
    void checkPrevious(const std::string& json, std::span<const std::uint8_t> signature,
                       std::span<const std::uint8_t> publicKey) const;
    std::int64_t sequence() const { return sequence_; }
    const std::vector<CatalogRelease>& releases() const { return releases_; }
    // New compatible extensions or newer versions, at most one entry per ID.
    std::vector<std::size_t> offers(const Packages& local, const Host& host, bool updates) const;
    // Indices into this catalog in dependency order. No I/O or native loading.
    std::vector<std::size_t> downloads(const Requirements& requested, const Packages& local,
                                       const Host& host) const;
    // After confirmation, bind the downloaded bytes to the exact entry shown.
    Package installApproved(std::size_t index, const std::filesystem::path& archive,
                            const std::filesystem::path& root) const;
private:
    friend class CatalogClient;
    Catalog() = default;
    static Catalog parse(const std::string& json, std::int64_t minimumSequence);
    void checkExpiry() const;
    std::int64_t sequence_ = 0, expires_ = 0;
    std::string digest_;
    std::vector<CatalogRelease> releases_;
};
} // namespace fg::extensions
