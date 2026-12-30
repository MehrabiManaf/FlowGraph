// SPDX-License-Identifier: MIT
#include "Online.hpp"
#include "Install.hpp"
#include "FileIo.hpp"
#include <FlowGraphExtensions/Store.hpp>
#include <picosha2.h>
#include <fstream>
#include <random>
#include <stdexcept>

namespace fg::extensions {
namespace fs = std::filesystem;
namespace {
const std::string source = "https://github.com/MehrabiManaf/FlowGraph-Extensions/releases/latest/download/";

void active(std::stop_token stop) {
    if (stop.stop_requested()) throw std::runtime_error("Download cancelled.");
}

struct State {
    std::int64_t sequence = 0;
    std::string hash;
};

State readState(const fs::path& path) {
    State saved;
    const auto status = fs::symlink_status(path);
    if (!fs::exists(status)) return saved;
    if (!fs::is_regular_file(status) || fs::file_size(path) > 128 ||
        !(std::ifstream(path) >> saved.sequence >> saved.hash) || saved.sequence < 1 || saved.hash.size() != 64)
        throw std::runtime_error("Invalid local catalog state.");
    return saved;
}

struct Downloads {
    fs::path path;
    explicit Downloads(const fs::path& root) {
        std::random_device rand;
        path = root / (".download-" + std::to_string(rand()) + "-" + std::to_string(rand()));
        if (!fs::create_directory(path)) throw std::runtime_error("Cannot stage downloads.");
    }
    ~Downloads() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    fs::path file(std::size_t i) const { return path / (std::to_string(i) + ".fgext"); }
    fs::path download(const CatalogRelease& release, std::size_t index, const Fetch& fetch, std::stop_token stop) const {
        const auto target = file(index);
        std::ofstream out(target, std::ios::binary);
        if (!out) throw std::runtime_error("Cannot stage extension file.");
        std::uint64_t remaining = release.bytes;
        picosha2::hash256_one_by_one hash;
        fetch(release.url, stop, [&](std::string_view part) {
            active(stop);
            if (part.size() > remaining) throw std::runtime_error("Download exceeds the expected size.");
            remaining -= part.size();
            hash.process(part.begin(), part.end());
            if (!out.write(part.data(), static_cast<std::streamsize>(part.size())))
                throw std::runtime_error("Cannot save extension download.");
        });
        out.close();
        if (!out || remaining) throw std::runtime_error("Incomplete extension download.");
        hash.finish();
        if (picosha2::get_hash_hex_string(hash) != release.sha256)
            throw std::runtime_error("Downloaded extension SHA-256 mismatch.");
        return target;
    }
};
}

void auditAssets(const Catalog& catalog, const fs::path& directory, const Fetch& fetch) {
    for (const auto& release : catalog.releases()) {
        const auto name = release.url.substr(release.url.rfind('/') + 1);
        try {
            if (fetch) {
                Downloads scratch(directory);
                auditArchive(scratch.download(release, 0, fetch, {}), release);
            } else {
                auditArchive(directory / name, release);
            }
        } catch (const std::exception& error) {
            throw std::runtime_error(name + ": " + error.what());
        }
    }
}

CatalogClient::CatalogClient(fs::path home, std::vector<std::uint8_t> key, Fetch fetch)
    : home_(std::move(home)), key_(std::move(key)), fetch_(std::move(fetch)) {
    if (!home_.is_absolute()) throw std::invalid_argument("Expected an absolute extension store.");
    state_ = home_ / (".catalog-" + picosha2::hash256_hex_string(key_));
}

CatalogClient CatalogClient::official() {
    return {extensionHome(), officialKey()};
}

std::vector<std::uint8_t> CatalogClient::officialKey() {
    return {FG_CATALOG_KEY_BYTES};
}

Catalog CatalogClient::refresh(std::stop_token stop) const {
    if (!configured()) throw std::runtime_error("No trusted catalog key in this build.");
    const auto get = [&](const char* name, std::size_t limit) {
        active(stop);
        std::string data;
        fetch_(source + name, stop, [&](std::string_view part) {
            active(stop);
            if (part.size() > limit - data.size()) throw std::runtime_error("Catalog download exceeds size limit.");
            data.append(part);
        });
        return data;
    };
    const auto signature = get("catalog.sig", 64);
    const auto json = get("catalog.json", Catalog::maxBytes);
    active(stop);
    auto result = Catalog::verify(json, {reinterpret_cast<const std::uint8_t*>(signature.data()), signature.size()}, key_);
    fs::create_directories(home_);
    const auto lock = packageLease(state_, true);
    const auto saved = readState(state_);
    if (result.sequence() < saved.sequence ||
        (result.sequence() == saved.sequence && result.digest_ != saved.hash))
        throw std::runtime_error("Outdated or conflicting extension catalog.");
    if (result.sequence() > saved.sequence)
        file::replace(file::utf8(state_), std::to_string(result.sequence()) + " " + result.digest_);
    return result;
}

Packages CatalogClient::installApproved(const Catalog& catalog, const std::vector<std::size_t>& plan,
                                        std::stop_token stop) const {
    const auto checkCurrent = [&] {
        active(stop);
        catalog.checkExpiry();
        const auto saved = readState(state_);
        if (!configured() || saved.sequence != catalog.sequence() || saved.hash != catalog.digest_)
            throw std::runtime_error("The catalog changed. Refresh and review the download again.");
    };
    checkCurrent();
    Downloads downloads(home_);
    // Finish and hash every transfer before publishing even the first dependency.
    for (const auto index : plan) {
        active(stop);
        downloads.download(catalog.releases().at(index), index, fetch_, stop);
    }
    const auto lock = packageLease(state_, true);
    checkCurrent();
    Packages result;
    for (const auto index : plan)
        result.push_back(catalog.installApproved(index, downloads.file(index), home_));
    return result;
}
} // namespace fg::extensions
