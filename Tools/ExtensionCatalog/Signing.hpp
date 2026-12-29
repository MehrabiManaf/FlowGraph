// SPDX-License-Identifier: MIT
#pragma once
#include <filesystem>
#include <string>
#include <string_view>

namespace signing {
namespace fs = std::filesystem;
inline constexpr auto publicFile = "catalog-key.bin";
inline constexpr auto privateFile = "catalog-private.fgkey";
std::string publicKey(const fs::path& path);
void generate(const fs::path& directory, std::string_view passphrase);
void sign(const fs::path& directory, const fs::path& catalog, std::string hash, std::string_view passphrase);
void verify(const fs::path& catalog, const fs::path& signature, const fs::path& key);
}
