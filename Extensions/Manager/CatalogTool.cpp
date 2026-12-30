// SPDX-License-Identifier: MIT
#include "Online.hpp"
#include "ToolFiles.hpp"
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using fg::extensions::Catalog;
using namespace catalogtool;

namespace {
const fs::path officialKey = "Extensions/Manager/catalog-key.bin";

void prepare(const fs::path& recipe, const fs::path& output) {
    const auto json = Catalog::prepare(read(recipe, Catalog::maxBytes), recipe.parent_path());
    writeNew(output, json);
    std::cout << "Prepared " << json.size() << " bytes for signing.\nSHA-256: " << digest(json) << '\n';
}

// Only fixed commands and a validated full commit ID are passed to the shell.
std::string git(const std::string& command) {
#ifdef _WIN32
    FILE* pipe = _popen(command.c_str(), "rb");
#else
    FILE* pipe = popen(command.c_str(), "r");
#endif
    if (!pipe) throw std::runtime_error("Git is required for staging.");
    char result[128];
    const auto n = std::fread(result, 1, sizeof(result), pipe);
    const bool failed = std::ferror(pipe) != 0;
#ifdef _WIN32
    const int status = _pclose(pipe);
#else
    const int status = pclose(pipe);
#endif
    if (status || failed || n == sizeof(result)) throw std::runtime_error("Cannot read the committed FlowGraph revision or public key.");
    return {result, n};
}

struct SignedPair {
    std::string json, sig;
};

bool matches(const std::string& data, std::string expected) {
    for (auto& c : expected) if (c >= 'A' && c <= 'F') c += 'a' - 'A';
    return digest(data) == expected;
}

SignedPair readFirst(const fs::path& root, const std::string& key, const std::string* reviewed = nullptr) {
    SignedPair pair{read(root / "catalog.json", Catalog::maxBytes), read(root / "catalog.sig", 64)};
    if (reviewed && !matches(pair.json, *reviewed)) throw std::runtime_error("Catalog differs from the reviewed SHA-256.");
    const auto catalog = Catalog::verify(pair.json, binary(pair.sig), binary(key));
    if (catalog.sequence() != 1) throw std::runtime_error("First catalog must have sequence 1.");
    auditAssets(catalog, root);
    return pair;
}

// The two expected hashes come from separate reviews, never from the transfer directory.
void importFirstKey(const fs::path& root, const std::string& fingerprint, const std::string& reviewed) {
    if (fs::exists(officialKey)) throw std::runtime_error("A public key is already pinned.");
    const auto key = read(root / "catalog-key.bin", 32);
    if (!matches(key, fingerprint)) throw std::runtime_error("Public key differs from the offline fingerprint.");
    readFirst(root, key, &reviewed);
    writeNew(officialKey, key);
    std::cout << "Verified first catalog. Review and commit " << officialKey
              << " before staging.\nPublic key SHA-256: " << fingerprint << "\nCatalog SHA-256: " << reviewed << '\n';
}

void firstCatalog(bool stage, const fs::path& root, const fs::path& checkout) {
    const auto repo = checkout.empty() ? root / "FlowGraph-Extensions" : checkout;
    const auto workflow = read("Tools/ExtensionCatalog/Publish.yml", 128 * 1024);
    const auto destination = repo / ".github/workflows/catalog.yml";
    if (!stage) {
        if (!checkout.empty()) {
            if (!fs::exists(repo / ".git")) throw std::runtime_error("Expected an empty Git checkout.");
            for (const auto& entry : fs::directory_iterator(repo))
                if (entry.path().filename() != ".git") throw std::runtime_error("Catalog checkout must be empty.");
            for (auto dir = fs::canonical(fs::absolute(root).parent_path()); ; dir = dir.parent_path()) {
                if (fs::equivalent(dir, repo)) throw std::runtime_error("Keep signing inputs outside the catalog checkout.");
                if (dir == dir.root_path()) break;
            }
        }
        if (!fs::create_directory(root)) throw std::runtime_error("Choose a new working directory.");
        const auto expires = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch() + std::chrono::hours(90 * 24)).count();
        writeNew(root / "releases.json", "{\"schemaVersion\":1,\"sequence\":1,\"expires\":" +
                 std::to_string(expires) + ",\"releases\":[]}\n");
        prepare(root / "releases.json", root / "catalog.json");
        fs::create_directories(destination.parent_path());
        writeNew(destination, workflow);
        writeNew(repo / ".gitattributes", "candidate/catalog.json binary\ncandidate/catalog.sig binary\n");
        writeNew(repo / ".gitignore", "*\n!/.github/\n!/.github/workflows/\n!/.github/workflows/catalog.yml\n"
                 "!/.gitattributes\n!/.gitignore\n!/README.md\n!/candidate/\n!/candidate/catalog.json\n!/candidate/catalog.sig\n");
        writeNew(repo / "README.md", "# FlowGraph extension catalog\n\n"
                 "FlowStudio reads the signed catalog from the latest stable release of this repository.\n"
                 "The files under candidate/ are for review. Publishers host their own extension packages.\n"
                 "FileSystem and Graphics come with FlowGraph.\n\n"
                 "See the [catalog guide](https://github.com/MehrabiManaf/FlowGraph/blob/master/Docs/ExtensionCatalog.md) "
                 "for review and publication. Keep signing keys offline.\n");
        std::cout << "Expires (Unix seconds): " << expires << "\nRepository: " << repo << '\n';
        return;
    }
    if (fs::exists(repo / "candidate")) throw std::runtime_error("Candidate already staged.");
    if (workflow != read(destination, 128 * 1024)) throw std::runtime_error("Publication workflow changed.");
    const auto key = read(officialKey, 32);
    auto revision = git("git rev-parse --verify HEAD");
    while (!revision.empty() && (revision.back() == '\r' || revision.back() == '\n')) revision.pop_back();
    if (revision.size() != 40 || revision.find_first_not_of("0123456789abcdef") != std::string::npos ||
        git("git cat-file blob " + revision + ":Extensions/Manager/catalog-key.bin") != key)
        throw std::runtime_error("Public key differs from the committed key.");
    const auto [json, sig] = readFirst(root, key);
    const auto pending = root / "verified-pair";
    if (!fs::create_directory(pending)) throw std::runtime_error("Review the previous staging attempt.");
    writeNew(pending / "catalog.json", json);
    writeNew(pending / "catalog.sig", sig);
    fs::rename(pending, repo / "candidate");
    std::cout << "Staged locally: " << repo / "candidate" << "\nPublic key SHA-256: " << digest(key)
              << "\nFLOWGRAPH_COMMIT: " << revision << '\n';
}
}

int main(int argc, char** argv) {
    try {
        if (argc == 5 && std::string_view(argv[1]) == "first-import") {
            importFirstKey(argv[2], argv[3], argv[4]);
            return 0;
        }
        if ((argc == 3 || argc == 4) && (std::string_view(argv[1]) == "first-prepare" || std::string_view(argv[1]) == "first-stage")) {
            firstCatalog(std::string_view(argv[1]) == "first-stage", argv[2], argc == 4 ? argv[3] : "");
            return 0;
        }
        if (argc == 6 && std::string_view(argv[1]) == "audit") {
            const fs::path candidate(argv[2]);
            const auto key = read(argv[3], 32);
            const auto catalog = Catalog::verify(read(candidate / "catalog.json", Catalog::maxBytes),
                binary(read(candidate / "catalog.sig", 64)), binary(key));
            if (std::string_view(argv[4]) == "--first") {
                if (catalog.sequence() != 1) throw std::runtime_error("First catalog must have sequence 1.");
            } else {
                const fs::path previous(argv[4]);
                catalog.checkPrevious(read(previous / "catalog.json", Catalog::maxBytes),
                    binary(read(previous / "catalog.sig", 64)), binary(key));
            }
            if (std::string_view(argv[5]) == "--online")
                auditAssets(catalog, fs::temp_directory_path(), fg::extensions::fetchHttps);
            else
                auditAssets(catalog, argv[5]);
            std::cout << "Audited catalog " << catalog.sequence() << " (" << catalog.releases().size()
                      << " packages).\n";
            return 0;
        }
        if (argc == 4 && std::string_view(argv[1]) == "prepare") {
            prepare(argv[2], argv[3]);
            return 0;
        }
        if (argc == 5 && std::string_view(argv[1]) == "verify") {
            const auto signature = read(argv[3], 64);
            const auto json = read(argv[2], Catalog::maxBytes);
            const auto catalog = std::string_view(argv[4]) == "--embedded"
                ? Catalog::verify(json, binary(signature), fg::extensions::CatalogClient::officialKey())
                : Catalog::verify(json, binary(signature), binary(read(argv[4], 32)));
            std::cout << "Verified catalog " << catalog.sequence() << '\n';
            for (const auto& entry : catalog.releases()) {
                const auto& m = entry.manifest;
                std::cout << m.id << ' ' << m.version.str() << ' ' << m.platform << '-' << m.architecture
                          << " ABI " << m.pluginAbi << ' ' << entry.bytes << " bytes\n";
            }
            return 0;
        }
        std::cerr << "Usage: fgext-catalog prepare recipe.json catalog.json\n"
                     "       fgext-catalog first-prepare <new-directory> [catalog-checkout]\n"
                     "       fgext-catalog first-import <working-directory> <public-key-sha256> <catalog-sha256>\n"
                     "       fgext-catalog first-stage <working-directory> [catalog-checkout]\n"
                     "       fgext-catalog verify catalog.json catalog.sig <trusted-key.bin|--embedded>\n"
                     "       fgext-catalog audit candidate-dir trusted-key.bin <previous-dir|--first> <assets-dir|--online>\n";
        return 2;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
