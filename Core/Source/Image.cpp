// SPDX-License-Identifier: MIT
#include <FlowGraph/SharedTypes/Image.hpp>
#include <algorithm>
#include <cstdlib>
#include <limits>
#if defined(__SSE2__) || (defined(_M_X64) && !defined(_M_ARM64EC))
#include <emmintrin.h>
#endif

namespace fg {
namespace {

// RGBA and BGRA have the same alpha position. Work within each logical
// row: the storage may be unaligned, padded or upside down.
void premultiplyRow(std::span<const std::uint8_t> row, std::uint8_t* dest) {
    const auto* src = row.data();
    size_t remaining = row.size();
#if defined(__SSE2__) || (defined(_M_X64) && !defined(_M_ARM64EC))
    const auto scale = [](__m128i channels) {
        // Two pixels in 16-bit lanes. Multiply the alpha lanes by 255
        // to preserve them. (x + 128 + ((x + 128) >> 8)) >> 8 is the
        // exact rounded division by 255 for x in [0, 255 * 255].
        auto alpha = _mm_shufflelo_epi16(channels, _MM_SHUFFLE(3, 3, 3, 3));
        alpha = _mm_shufflehi_epi16(alpha, _MM_SHUFFLE(3, 3, 3, 3));
        alpha = _mm_or_si128(alpha, _mm_set_epi16(255, 0, 0, 0, 255, 0, 0, 0));
        const auto biased = _mm_add_epi16(_mm_mullo_epi16(channels, alpha), _mm_set1_epi16(128));
        return _mm_srli_epi16(_mm_add_epi16(biased, _mm_srli_epi16(biased, 8)), 8);
    };
    for (; remaining >= 16; remaining -= 16, src += 16, dest += 16) {
        const auto pixels = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src));
        const auto lo = scale(_mm_unpacklo_epi8(pixels, _mm_setzero_si128()));
        const auto hi = scale(_mm_unpackhi_epi8(pixels, _mm_setzero_si128()));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dest), _mm_packus_epi16(lo, hi));
    }
#endif
    for (; remaining; remaining -= 4, src += 4, dest += 4) {
        for (int i = 0; i < 3; ++i)
            dest[i] = static_cast<std::uint8_t>((src[i] * src[3] + 127) / 255);
        dest[3] = src[3];
    }
}

} // namespace

// Keep the shared_ptr control block and its deleter in Core. A canvas can
// retain this snapshot after the plugin requesting it has been unloaded.
std::shared_ptr<Image> Image::snapshot() const {
    return std::make_shared<Image>(*this);
}

void Image::replacePixels(const Image& frame) {
    if (frame.width() != width_ || frame.height() != height_) throw ScriptError("Image size mismatch.");
    plane_ = frame.plane_;
    format_ = frame.format_;
    alpha_ = frame.alpha_;
    ++revision_;
}

int Image::channels(PixelFormat format) {
    switch (format) {
    case PixelFormat::Gray8: return 1;
    case PixelFormat::RGB8: case PixelFormat::BGR8: return 3;
    case PixelFormat::RGBA8: case PixelFormat::BGRA8: return 4;
    }
    throw ScriptError("Unknown pixel format.");
}

std::shared_ptr<Image> Image::create(std::int64_t w, std::int64_t h, PixelFormat format, ImagePlane plane, AlphaMode alpha) {
    if (w <= 0 || h <= 0 || w > std::numeric_limits<int>::max() || h > std::numeric_limits<int>::max())
        throw ScriptError("Invalid image dimensions.");
    const auto bytes = w * channels(format);
    if (!plane.stride) plane.stride = bytes;
    const auto size = plane.storage.size();
    if (plane.offset > size || size - plane.offset < std::uint64_t(bytes) ||
        plane.stride == std::numeric_limits<std::int64_t>::min() || std::abs(plane.stride) < bytes)
        throw ScriptError("Invalid pixel row or stride.");
    const auto room = plane.stride < 0 ? plane.offset : size - plane.offset - std::size_t(bytes);
    if (std::uint64_t(h - 1) > room / std::uint64_t(std::abs(plane.stride)))
        throw ScriptError("Pixel buffer is too small for the specified dimensions and stride.");
    if (channels(format) != 4) alpha = AlphaMode::Opaque;
    return std::shared_ptr<Image>(new Image(int(w), int(h), format, std::move(plane), alpha));
}

std::span<const std::uint8_t> Image::row(int y) const {
    if (y < 0 || y >= height_) throw ScriptError("Pixel row outside the image.");
    return {plane_.storage.data() + plane_.offset + y * plane_.stride, std::size_t(width_) * channels(format_)};
}

Bytes Image::pixels(PixelFormat format, AlphaMode alpha) const {
    const auto src = channels(format_), dst = channels(format);
    if (format == format_ && (dst != 4 || (alpha == alpha_ && alpha != AlphaMode::Opaque)) &&
        plane_.offset == 0 && plane_.stride == std::int64_t(width_) * src && plane_.storage.size() == std::uint64_t(byteCount()))
        return plane_.storage;
    if (std::uint64_t(width_) * height_ > std::string().max_size() / dst) throw ScriptError("Image is too large.");
    std::string out(std::size_t(width_) * height_ * dst, '\0');
    auto* to = reinterpret_cast<std::uint8_t*>(out.data());
    if (format_ == format && src == 4 && alpha_ == AlphaMode::Straight && alpha == AlphaMode::Premultiplied) {
        for (int y = 0; y < height_; ++y) {
            const auto source = row(y);
            premultiplyRow(source, to);
            to += source.size();
        }
        return Bytes(std::move(out));
    }
    const bool fromBgr = format_ == PixelFormat::BGR8 || format_ == PixelFormat::BGRA8;
    const bool toBgr = format == PixelFormat::BGR8 || format == PixelFormat::BGRA8;
    for (int y = 0; y < height_; ++y) {
        auto* p = row(y).data();
        for (int x = 0; x < width_; ++x, p += src, to += dst) {
            const int a = alpha_ == AlphaMode::Opaque ? 255 : p[3];
            const auto channel = [&](int i) -> std::uint8_t {
                int c = p[src == 1 ? 0 : i];
                if (a != 255) {
                    const bool premultiply = dst == 4 && alpha == AlphaMode::Premultiplied;
                    if (alpha_ == AlphaMode::Premultiplied && !premultiply)
                        c = a ? std::min(255, (255 * c + a / 2) / a) : 0;
                    else if (alpha_ == AlphaMode::Straight && premultiply) c = (c * a + 127) / 255;
                }
                return static_cast<std::uint8_t>(c);
            };
            const auto r = channel(fromBgr ? 2 : 0), g = channel(1), b = channel(fromBgr ? 0 : 2);
            if (dst == 1) to[0] = static_cast<std::uint8_t>((77 * r + 150 * g + 29 * b + 128) >> 8);
            else {
                to[0] = toBgr ? b : r;
                to[1] = g;
                to[2] = toBgr ? r : b;
                if (dst == 4) to[3] = static_cast<std::uint8_t>(alpha == AlphaMode::Opaque ? 255 : a);
            }
        }
    }
    return Bytes(std::move(out));
}

} // namespace fg
