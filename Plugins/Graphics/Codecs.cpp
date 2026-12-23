// SPDX-License-Identifier: MIT
#include "Graphics.hpp"
#include "FileIo.hpp"
#include <algorithm>
#include <cctype>
#include <limits>

#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 65535
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

namespace graphics {
namespace {
constexpr std::size_t maxEncoded = 256 * 1024 * 1024;
struct Output {
    std::string bytes;
    bool failed = false;
    static void write(void* target, void* data, int size) noexcept {
        auto& out = *static_cast<Output*>(target);
        if (out.failed) return;
        try { out.bytes.append(static_cast<const char*>(data), std::size_t(size)); }
        catch (...) { out.failed = true; }
    }
};
}

Picture decode(Bytes data) {
    if (data.empty() || data.size() > maxEncoded) throw ScriptError("Expected 1 byte to 256 MiB of encoded image data.");
    int w = 0, h = 0, channels = 0;
    const auto size = static_cast<int>(data.size());
    if (!stbi_info_from_memory(data.data(), size, &w, &h, &channels)) {
        if (data.view().substr(0, 4096).find("<svg") != std::string_view::npos) return decodeSvg(data.view());
        throw ScriptError("Expected PNG, JPEG or SVG image data.");
    }
    const auto count = pixelCount(w, h);
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
        stbi_load_from_memory(data.data(), size, &w, &h, &channels, 4), stbi_image_free);
    if (!pixels || count != pixelCount(w, h)) throw ScriptError("Could not decode the image.");
    return Image::create(w, h, PixelFormat::RGBA8, {Bytes(pixels.get(), count * 4)});
}

Picture load(const std::string& path) {
    std::ifstream input(file::path(path), std::ios::binary | std::ios::ate);
    if (!input) throw ScriptError("Could not open image: " + path);
    const std::streamoff size = input.tellg();
    if (size <= 0 || std::uint64_t(size) > maxEncoded) throw ScriptError("Empty or oversized image file: " + path);
    std::string bytes(std::size_t(size), '\0');
    if (!input.seekg(0).read(bytes.data(), size)) throw ScriptError("Could not read image: " + path);
    return decode(Bytes(std::move(bytes)));
}

Bytes encode(const Image& image, std::string format, std::int64_t quality) {
    if (format.starts_with('.')) format.erase(0, 1);
    std::transform(format.begin(), format.end(), format.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    const int w = image.width(), h = image.height();
    pixelCount(w, h);
    Output out;
    bool ok;
    if (format == "png") {
        const auto pixels = image.pixels(PixelFormat::RGBA8);
        ok = stbi_write_png_to_func(Output::write, &out, w, h, 4, pixels.data(), w * 4) != 0;
    } else if (format == "jpg" || format == "jpeg") {
        if (quality < 1 || quality > 100) throw ScriptError("JPEG quality must be between 1 and 100.");
        // JPEG has no alpha channel. Composite on white.
        const auto pixels = image.pixels(PixelFormat::RGBA8, AlphaMode::Premultiplied);
        std::vector<std::uint8_t> rgb(pixels.size() / 4 * 3);
        for (std::size_t i = 0, j = 0; i < pixels.size(); i += 4)
            for (int c = 0; c < 3; ++c)
                rgb[j++] = std::uint8_t(std::min(255, pixels[i + c] + 255 - pixels[i + 3]));
        ok = stbi_write_jpg_to_func(Output::write, &out, w, h, 3, rgb.data(), int(quality)) != 0;
    } else throw ScriptError("Choose PNG or JPEG for image output.");
    if (!ok || out.failed || out.bytes.empty()) throw ScriptError("Image encoding failed.");
    return Bytes(std::move(out.bytes));
}

void save(const Image& image, const std::string& path, std::int64_t quality) {
    const auto bytes = encode(image, file::utf8(file::path(path).extension()), quality);
    file::replace(path, bytes.str());
}
} // namespace graphics
