// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "FileIo.hpp"
#include <filesystem>
#include <stdexcept>

namespace flowstudio {

// Reserve a new folder even when the user opens the same project twice.
inline std::string createProjectCopy(const std::string& preferencesFolder, const char* category,
                                     const char* filename, const std::string& document, const char* suffix = "") {
    namespace fs = std::filesystem;
    if (preferencesFolder.empty()) throw std::runtime_error("Could not locate the FlowStudio preferences folder.");
    const auto root = fg::file::path(preferencesFolder) / category;
    fs::create_directories(root);
    const fs::path file = filename;
    const auto stem = file.stem().string() + suffix;
    auto directory = root / stem;
    for (std::size_t attempt = 2; !fs::create_directory(directory); ++attempt)
        directory = root / (stem + "-" + std::to_string(attempt));
    const auto path = fg::file::utf8(directory / file);
    try {
        fg::file::replace(path, document);
    } catch (...) {
        std::error_code ignored;
        fs::remove(directory, ignored);
        throw;
    }
    return path;
}

}
