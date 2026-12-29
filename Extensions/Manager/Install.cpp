// SPDX-License-Identifier: MIT
#include "Install.hpp"
#include "Catalog.hpp"
#include <miniz.h>
#include <picosha2.h>
#include <algorithm>
#include <fstream>
#include <FlowGraphExtensions/PackageEntries.hpp>
#include <random>
#include <stdexcept>

namespace fg::extensions {
namespace fs = std::filesystem;
namespace {

struct Reader {
    std::vector<unsigned char> bytes;
    mz_zip_archive zip{};
    Reader(const Reader&) = delete;
    explicit Reader(const fs::path& path, const CatalogRelease* expected = nullptr) {
        if (path.extension() != ".fgext" || !fs::is_regular_file(path))
            throw std::runtime_error("Choose a .fgext file.");
        const auto size = fs::file_size(path);
        if (expected && size != expected->bytes) throw std::runtime_error("Catalog archive size mismatch.");
        if (!size || size > PackageEntries::maxArchiveBytes) throw std::runtime_error("Empty archive or file larger than 512 MiB.");
        bytes.resize(static_cast<std::size_t>(size));
        std::ifstream input(path, std::ios::binary);
        if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())) ||
            input.peek() != std::char_traits<char>::eof()) throw std::runtime_error("Could not read the extension archive.");
    }
    ~Reader() { if (zip.m_pState) mz_zip_reader_end(&zip); }

    ArchiveInfo inspect(const std::string* expected = nullptr) {
        ArchiveInfo info{};
        info.archiveBytes = bytes.size();
        info.sha256 = picosha2::hash256_hex_string(bytes);
        if (expected && *expected != info.sha256) throw std::runtime_error("Extension archive SHA-256 mismatch.");
        if (!mz_zip_reader_init_mem(&zip, bytes.data(), bytes.size(), MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY))
            throw std::runtime_error("Invalid ZIP archive.");
        if (zip.m_total_files > PackageEntries::maxEntries) throw std::runtime_error("More than 4096 archive entries.");
        PackageEntries entries;
        std::set<std::string> files;
        for (mz_uint i = 0; i < zip.m_total_files; ++i) {
            mz_zip_archive_file_stat stat{};
            if (!mz_zip_reader_file_stat(&zip, i, &stat) || !stat.m_is_supported || stat.m_is_encrypted ||
                !mz_zip_validate_file(&zip, i, MZ_ZIP_FLAG_VALIDATE_HEADERS_ONLY))
                throw std::runtime_error("Corrupt or unsupported ZIP entry.");
            std::string name = stat.m_filename;
            if (name.empty() || name.size() > 240 || name.size() + 1 != mz_zip_reader_get_filename(&zip, i, nullptr, 0))
                throw std::runtime_error("Invalid archive filename.");
            const auto kind = (stat.m_external_attr >> 16) & 0170000u;
            const bool dir = stat.m_is_directory != 0;
            if ((kind && kind != (dir ? 0040000u : 0100000u)) || (stat.m_external_attr & 0x400u) ||
                (dir && stat.m_uncomp_size)) throw std::runtime_error("Links and special files are not allowed.");
            if (dir && name.back() == '/') name.pop_back();
            entries.add(name, dir, stat.m_uncomp_size);
            if (dir) continue;
            files.insert(name);
            if (name == "extension.json") {
                if (stat.m_uncomp_size > 256 * 1024) throw std::runtime_error("Manifest too large.");
                std::string json(static_cast<std::size_t>(stat.m_uncomp_size), '\0');
                if (!mz_zip_reader_extract_to_mem(&zip, i, json.data(), json.size(), 0))
                    throw std::runtime_error("Cannot read extension.json.");
                info.manifest = Manifest::parse(json);
                info.manifestJson = std::move(json);
            }
        }
        info.unpackedBytes = entries.unpackedBytes();
        const auto& m = info.manifest;
        if (m.id.empty()) throw std::runtime_error("Missing extension.json.");
        if (bundledId(m.id)) throw std::runtime_error("Bundled extensions are updated with FlowGraph.");
        const auto require = [&](const std::string& file) {
            if (!file.empty() && !files.contains(file)) throw std::runtime_error("Missing file: " + file);
        };
        require(m.runtime);
        require(m.gui);
        require(m.icon);
        for (const auto& control : m.controls) require(control);
        return info;
    }

    void extract(const fs::path& staging) {
        struct Output {
            std::ofstream stream;
            std::uint64_t remaining;
            static size_t write(void* context, mz_uint64, const void* data, size_t size) {
                auto& out = *static_cast<Output*>(context);
                if (size > out.remaining) return 0;
                out.remaining -= size;
                out.stream.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
                return out.stream ? size : 0;
            }
        };
        for (mz_uint i = 0; i < zip.m_total_files; ++i) {
            mz_zip_archive_file_stat stat{};
            if (!mz_zip_reader_file_stat(&zip, i, &stat)) throw std::runtime_error("Invalid ZIP entry.");
            if (stat.m_is_directory) continue;
            const auto file = staging / stat.m_filename;
            fs::create_directories(file.parent_path());
            Output out{std::ofstream(file, std::ios::binary), stat.m_uncomp_size};
            if (!out.stream || !mz_zip_reader_extract_to_callback(&zip, i, &Output::write, &out, 0) || out.remaining)
                throw std::runtime_error("Extraction failed for " + std::string(stat.m_filename));
            out.stream.close();
            if (!out.stream) throw std::runtime_error("Could not finish writing " + std::string(stat.m_filename));
        }
    }
};

// Only clean directories this operation created inside the selected store.
struct Staging {
    fs::path path;
    explicit Staging(const fs::path& root) {
        std::random_device random;
        path = root / (".stage-" + std::to_string(random()) + "-" + std::to_string(random()));
        if (!fs::create_directory(path)) throw std::runtime_error("Cannot create an extension staging directory.");
    }
    ~Staging() {
        std::error_code ec;
        if (!path.empty()) fs::remove_all(path, ec);
    }
};
}

ArchiveInfo inspectArchive(const fs::path& path) { return Reader(path).inspect(); }

void auditArchive(const fs::path& path, const CatalogRelease& expected) {
    if (!fs::is_regular_file(fs::symlink_status(path))) throw std::runtime_error("Expected a regular archive.");
    Reader reader(path, &expected);
    const auto info = reader.inspect(&expected.sha256);
    if (info.manifest != expected.manifest) throw std::runtime_error("Archive manifest differs from the catalog.");
    // Also decompress each payload and check its CRC before publication, without installing it.
    for (mz_uint i = 0; i < reader.zip.m_total_files; ++i)
        if (!mz_zip_validate_file(&reader.zip, i, 0)) throw std::runtime_error("Corrupt archive payload.");
}

static Package installChecked(const fs::path& path, const std::string& approved, const fs::path& root,
                              const CatalogRelease* expected) {
    Reader reader(path, expected);
    auto info = reader.inspect(&approved);
    if (expected && info.manifest != expected->manifest)
        throw std::runtime_error("Archive manifest differs from the catalog.");
    if (auto reason = info.manifest.incompatibility(Host::current()); !reason.empty()) throw std::runtime_error(reason);
    const auto target = installPath(root, info.manifest);
    fs::create_directories(root);
    const auto lease = packageLease(target, true);
    if (fs::exists(target)) throw std::runtime_error("This version is already installed.");
    Staging staging(root);
    reader.extract(staging.path);
    auto manifest = Manifest::inspect(staging.path);
    fs::rename(staging.path, target);
    staging.path.clear();
    return {std::move(manifest), fs::canonical(target), PackageOrigin::Installed};
}

Package install(const fs::path& path, const std::string& approved, const fs::path& root) {
    return installChecked(path, approved, root, nullptr);
}

Package Catalog::installApproved(std::size_t index, const fs::path& path, const fs::path& root) const {
    checkExpiry();
    const auto& entry = releases_.at(index);
    return installChecked(path, entry.sha256, root, &entry);
}

void uninstall(const Package& package, const fs::path& root) {
    const auto path = installPath(root, package.manifest);
    if (package.origin != PackageOrigin::Installed || !fs::is_directory(fs::symlink_status(path)) ||
        fs::canonical(path) != package.directory || package.directory.parent_path() != fs::canonical(root))
        throw std::runtime_error("Expected an installed extension.");
    const auto lease = packageLease(path, true);
    if (installPath(root, Manifest::inspect(path)) != path) throw std::runtime_error("Package identity changed.");
    Staging trash(root);
    fs::rename(path, trash.path / "removed");
}
} // namespace fg::extensions
