// SPDX-License-Identifier: MIT
#include "Signing.hpp"
#include "ToolFiles.hpp"
#include <FlowGraph/Json.hpp>
#include <monocypher.h>
#include <optional/monocypher-ed25519.h>
#include <algorithm>
#include <chrono>
#include <memory>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#else
#include <sys/stat.h>
#endif

namespace signing {
using namespace catalogtool;
namespace {
constexpr std::size_t maxBytes = 4 * 1024 * 1024;
template<std::size_t N> struct Secret {
    std::uint8_t data[N]{};
    ~Secret() { crypto_wipe(data, N); }
};

void randomBytes(std::uint8_t* out, std::size_t count) {
#ifdef _WIN32
    if (BCryptGenRandom(nullptr, out, static_cast<ULONG>(count), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
#else
    if (!std::ifstream("/dev/urandom", std::ios::binary).read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(count)))
#endif
        throw std::runtime_error("System random generator unavailable.");
}

void outsideGit(fs::path dir) {
    for (dir = fs::canonical(dir); ; dir = dir.parent_path()) {
        if (fs::exists(dir / ".git")) throw std::runtime_error("Keep the signing key outside Git checkouts.");
        if (dir == dir.root_path()) break;
    }
}

// Version 1 uses a fixed KDF cost. Authenticate the header and encrypt the Ed25519 seed.
// The public key is derived again at unlock, then checked against the separate public file.
constexpr std::string_view magic = "FGKEY001";
constexpr std::size_t salt = 8, nonce = salt + 16, ciphertext = nonce + 24, tag = ciphertext + 32, fileSize = tag + 16;

void derive(Secret<32>& key, std::string_view passphrase, const std::uint8_t* header) {
    constexpr crypto_argon2_config config{CRYPTO_ARGON2_ID, 65536, 3, 1};
    auto memory = std::make_unique_for_overwrite<std::uint64_t[]>(config.nb_blocks * 128);
    crypto_argon2(key.data, 32, memory.get(), config,
                  {binary(passphrase).data(), header + salt, static_cast<std::uint32_t>(passphrase.size()), 16},
                  crypto_argon2_no_extras);
}

void review(const std::string& json) {
    const auto doc = fg::Json::parse(json);
    if (!doc.isObject() || doc.members().size() != 4 || !doc["schemaVersion"].isInt() || doc["schemaVersion"].asInt() != 1 ||
        !doc["sequence"].isInt() || doc["sequence"].asInt() < 1 || !doc["expires"].isInt() ||
        !doc["releases"].isArray() || doc["releases"].size() > 4096)
        throw std::runtime_error("Invalid catalog header.");
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    if (doc["expires"].asInt() <= std::chrono::duration_cast<std::chrono::seconds>(now).count())
        throw std::runtime_error("Catalog expired.");
}

void check(const std::string& json, std::string_view sig, const std::string& pub) {
    if (sig.size() != 64 || crypto_ed25519_check(binary(sig).data(), binary(pub).data(), binary(json).data(), json.size()))
        throw std::runtime_error("Invalid catalog signature.");
}
} // namespace

std::string publicKey(const fs::path& path) {
    const auto pub = read(path, 32);
    if (pub.size() != 32 || pub.find_first_not_of('\0') == std::string::npos)
        throw std::runtime_error("Invalid public key.");
    return pub;
}

void generate(const fs::path& directory, std::string_view passphrase) {
    const auto path = fs::absolute(directory).lexically_normal();
    outsideGit(path.parent_path());
    if (std::count_if(passphrase.begin(), passphrase.end(), [](unsigned char b) { return (b & 0xc0) != 0x80; }) < 16)
        throw std::runtime_error("Use at least 16 characters.");
    if (fs::exists(path)) throw std::runtime_error("Choose a new private directory.");
    std::string file(fileSize, '\0');
    file.replace(0, magic.size(), magic);
    auto* bytes = reinterpret_cast<std::uint8_t*>(file.data());
    randomBytes(bytes + salt, ciphertext - salt);
    Secret<32> seed, key;
    Secret<64> secret;
    randomBytes(seed.data, 32);
    derive(key, passphrase, bytes);
    crypto_aead_lock(bytes + ciphertext, bytes + tag, key.data, bytes + nonce, bytes, ciphertext, seed.data, 32);
    std::string pub(32, '\0');
    crypto_ed25519_key_pair(secret.data, reinterpret_cast<std::uint8_t*>(pub.data()), seed.data);
#ifdef _WIN32
    if (!fs::create_directory(path))
#else
    if (::mkdir(path.c_str(), 0700) != 0)
#endif
        throw std::runtime_error("Cannot create private directory.");
    writeNew(path / privateFile, file);
    writeNew(path / publicFile, pub);
}

void sign(const fs::path& directory, const fs::path& catalog, std::string hash, std::string_view passphrase) {
    outsideGit(directory);
    if (catalog.filename() != "catalog.json" || !fs::is_regular_file(fs::symlink_status(catalog)))
        throw std::runtime_error("Expected a regular catalog.json file.");
    const auto json = read(catalog, maxBytes);
    for (char& c : hash) if (c >= 'A' && c <= 'F') c += 'a' - 'A';
    if (digest(json) != hash) throw std::runtime_error("Catalog differs from the reviewed SHA-256.");
    review(json);
    const auto pub = publicKey(directory / publicFile);
    const auto file = read(directory / privateFile, fileSize);
    if (file.size() != fileSize || !file.starts_with(magic)) throw std::runtime_error("Invalid signing key format.");
    const auto* bytes = binary(file).data();
    Secret<32> key, seed;
    Secret<64> secret;
    derive(key, passphrase, bytes);
    if (crypto_aead_unlock(seed.data, bytes + tag, key.data, bytes + nonce, bytes, ciphertext, bytes + ciphertext, 32))
        throw std::runtime_error("Cannot unlock signing key. Check the passphrase and key file.");
    std::string derived(32, '\0');
    crypto_ed25519_key_pair(secret.data, reinterpret_cast<std::uint8_t*>(derived.data()), seed.data);
    if (derived != pub) throw std::runtime_error("Signing key does not match the public key.");
    std::string sig(64, '\0');
    crypto_ed25519_sign(reinterpret_cast<std::uint8_t*>(sig.data()), secret.data, binary(json).data(), json.size());
    check(json, sig, pub);
    writeNew(catalog.parent_path() / "catalog.sig", sig);
}

void verify(const fs::path& catalog, const fs::path& signature, const fs::path& key) {
    const auto json = read(catalog, maxBytes);
    check(json, read(signature, 64), publicKey(key));
    review(json);
}
} // namespace signing
