// SPDX-License-Identifier: MIT
#pragma once
#include <picosha2.h>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

namespace catalogtool {
namespace fs = std::filesystem;
inline std::string read(const fs::path& path, std::size_t limit) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = in.tellg();
    if (size <= 0 || static_cast<std::uint64_t>(size) > limit)
        throw std::runtime_error("Missing, empty or oversized file: " + path.string());
    std::string bytes(static_cast<std::size_t>(size), '\0');
    if (!in.seekg(0).read(bytes.data(), size)) throw std::runtime_error("Cannot read " + path.string());
    return bytes;
}

inline std::span<const std::uint8_t> binary(std::string_view bytes) {
    return {reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()};
}

inline void writeNew(const fs::path& path, std::string_view data) {
#ifdef _WIN32
    FILE* f = nullptr;
    _wfopen_s(&f, path.c_str(), L"wbx");
#else
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    FILE* f = fd < 0 ? nullptr : fdopen(fd, "wb");
    if (!f && fd >= 0) close(fd);
#endif
    if (!f) throw std::runtime_error("Cannot create new file (already exists or inaccessible): " + path.string());
    const auto count = std::fwrite(data.data(), 1, data.size(), f);
    if (std::fclose(f) || count != data.size()) throw std::runtime_error("Failed to write " + path.string());
}

inline std::string digest(const std::string& data) {
    return picosha2::hash256_hex_string(data);
}
} // namespace catalogtool
