// SPDX-License-Identifier: MIT
#include "Signing.hpp"
#include "ToolFiles.hpp"
#include <chrono>
#include <iostream>

namespace fs = std::filesystem;
using namespace catalogtool;

namespace {
template<class Action> void reject(Action action, std::string_view reason) {
    try { action(); }
    catch (const std::exception& e) {
        if (std::string_view(e.what()).find(reason) != std::string_view::npos) return;
        throw;
    }
    throw std::runtime_error("Expected rejection: " + std::string(reason));
}

struct TemporaryDirectory {
    fs::path path = fs::temp_directory_path() /
        ("fg-sign-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TemporaryDirectory() {
        if (!fs::create_directory(path)) throw std::runtime_error("Cannot create temporary test directory.");
    }
    ~TemporaryDirectory() { std::error_code ec; fs::remove_all(path, ec); }
};
}

int main(int argc, char** argv) {
    try {
        if (argc != 2) throw std::runtime_error("Expected the rehearsal directory.");
        const fs::path root(argv[1]);
        const TemporaryDirectory temp;
        const auto keys = temp.path / "test keys";
        const auto first = root / "first/catalog.json";
        const auto hash = digest(read(first, 4096));
        constexpr auto password = "disposable test passphrase";
        reject([&] { signing::generate(keys, "short"); }, "16 characters");
        signing::generate(keys, password);
        reject([&] { signing::generate(keys, password); }, "new private directory");
        reject([&] { signing::sign(keys, first, hash, "wrong"); }, "unlock");
        reject([&] { signing::sign(keys, first, std::string(64, '0'), password); }, "SHA-256");
        const auto expired = temp.path / "catalog.json";
        writeNew(expired, R"({"schemaVersion":1,"sequence":1,"expires":1,"releases":[]})");
        reject([&] { signing::sign(keys, expired, digest(read(expired, 4096)), password); }, "expired");

        const auto other = temp.path / "other";
        signing::generate(other, password);
        fs::copy_file(keys / signing::publicFile, other / signing::publicFile, fs::copy_options::overwrite_existing);
        reject([&] { signing::sign(other, first, hash, password); }, "does not match");
        auto corrupted = read(other / signing::privateFile, 1024);
        corrupted.back() ^= 1;
        fs::remove(other / signing::privateFile);
        writeNew(other / signing::privateFile, corrupted);
        reject([&] { signing::sign(other, first, hash, password); }, "unlock");

        fs::copy_file(keys / signing::publicFile, root / "test-key.bin");
        for (const auto* folder : {"first", "second", "third"}) {
            const auto file = root / folder / "catalog.json";
            signing::sign(keys, file, digest(read(file, 4194304)), password);
            signing::verify(file, file.parent_path() / "catalog.sig", root / "test-key.bin");
        }
        reject([&] { signing::sign(keys, first, hash, password); }, "already exists");
        reject([&] { signing::verify(first, root / "second/catalog.sig", root / "test-key.bin"); }, "signature");
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
