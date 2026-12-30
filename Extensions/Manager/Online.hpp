// SPDX-License-Identifier: MIT
#pragma once
#include "Catalog.hpp"
#include <functional>
#include <stop_token>

namespace fg::extensions {
using Chunk = std::function<void(std::string_view)>;
using Fetch = std::function<void(const std::string&, std::stop_token, const Chunk&)>;
void fetchHttps(const std::string& url, std::stop_token stop, const Chunk& write);
// Publisher preflight. Without a transport, inspect the local release files.
void auditAssets(const Catalog& catalog, const std::filesystem::path& directory, const Fetch& fetch = {});

// A source is supplied by the application, never by a project or downloaded document.
class CatalogClient {
public:
    CatalogClient(std::filesystem::path home, std::vector<std::uint8_t> key, Fetch fetch = fetchHttps);
    static CatalogClient official();
    static std::vector<std::uint8_t> officialKey();
    bool configured() const { return key_.size() == 32; }
    Catalog refresh(std::stop_token stop = {}) const;
    // Install exactly the entries shown in the approval dialog, in dependency order.
    Packages installApproved(const Catalog& catalog, const std::vector<std::size_t>& plan,
                             std::stop_token stop = {}) const;
private:
    std::filesystem::path home_, state_;
    std::vector<std::uint8_t> key_;
    Fetch fetch_;
};
} // namespace fg::extensions
