// SPDX-License-Identifier: MIT
#include "Catalog.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using fg::extensions::Catalog;

namespace {
std::string read(const fs::path& path, std::size_t limit) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = in.tellg();
    if (size <= 0 || static_cast<std::uint64_t>(size) > limit)
        throw std::runtime_error("Missing, empty or oversized file: " + path.string());
    std::string bytes(static_cast<std::size_t>(size), '\0');
    if (!in.seekg(0).read(bytes.data(), size)) throw std::runtime_error("Cannot read " + path.string());
    return bytes;
}

std::span<const std::uint8_t> binary(const std::string& data) {
    return {reinterpret_cast<const std::uint8_t*>(data.data()), data.size()};
}
}

int main(int argc, char** argv) {
    try {
        if (argc == 4 && std::string_view(argv[1]) == "prepare") {
            const fs::path recipe(argv[2]);
            const auto json = Catalog::prepare(read(recipe, Catalog::maxBytes), recipe.parent_path());
            if (fs::exists(argv[3])) throw std::runtime_error("Output already exists. Choose a new catalog file.");
            std::ofstream out(argv[3], std::ios::binary);
            out << json;
            out.close();
            if (!out) throw std::runtime_error("Could not write the catalog.");
            std::cout << "Prepared " << json.size() << " bytes for signing.\n";
            return 0;
        }
        if (argc == 5 && std::string_view(argv[1]) == "verify") {
            const auto signature = read(argv[3], 64);
            const auto key = read(argv[4], 32);
            const auto catalog = Catalog::verify(read(argv[2], Catalog::maxBytes), binary(signature), binary(key));
            std::cout << "Verified catalog " << catalog.sequence() << '\n';
            for (const auto& entry : catalog.releases()) {
                const auto& m = entry.manifest;
                std::cout << m.id << ' ' << m.version.str() << ' ' << m.platform << '-' << m.architecture
                          << " ABI " << m.pluginAbi << ' ' << entry.bytes << " bytes\n";
            }
            return 0;
        }
        std::cerr << "Usage: fgext-catalog prepare recipe.json catalog.json\n"
                     "       fgext-catalog verify catalog.json catalog.sig trusted-key.bin\n";
        return 2;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
