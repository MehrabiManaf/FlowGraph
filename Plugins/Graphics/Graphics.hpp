// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraph/SharedTypes/Drawing.hpp>

namespace graphics {
using namespace fg;
using Picture = std::shared_ptr<Image>;

inline std::size_t pixelCount(std::int64_t width, std::int64_t height) {
    // Keep codec int-sized byte counts and raster allocations bounded.
    constexpr std::int64_t maxPixels = 64 * 1024 * 1024;
    if (width <= 0 || height <= 0 || width > 65535 || height > 65535 || width > maxPixels / height)
        throw ScriptError("Image dimensions must be positive, at most 65535 per side and 64 megapixels in total.");
    return std::size_t(width * height);
}

Picture decode(Bytes data);
Picture load(const std::string& path);
Bytes encode(const Image& image, std::string format, std::int64_t quality);
void save(const Image& image, const std::string& path, std::int64_t quality);
Picture decodeSvg(std::string_view source);
std::string exportSvg(const Drawing& drawing, std::int64_t width, std::int64_t height);
Picture render(const Drawing& drawing, int width, int height, Color background, const Image* base = nullptr);
} // namespace graphics
