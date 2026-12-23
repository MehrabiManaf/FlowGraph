// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraph/Value.hpp>
#include <span>

namespace fg {

// The order of channels in memory, independent of host byte order.
enum class PixelFormat { RGBA8, BGRA8, RGB8, BGR8, Gray8 };
enum class AlphaMode { Straight, Premultiplied, Opaque };

struct ImagePlane {
    Bytes storage;
    std::size_t offset = 0;   // logical row zero
    std::int64_t stride = 0;  // bytes, possibly negative. Zero selects tight packing.
};

// sRGB CPU pixels. Copy the Image (or retain a plane) to freeze its current
// immutable backing buffer before passing it to an asynchronous consumer.
// A codec or device with borrowed memory must take an owned snapshot on import.
class FG_CORE_EXPORT Image final : public std::enable_shared_from_this<Image> {
public:
    static constexpr std::uint32_t contractVersion = 1;
    static std::shared_ptr<Image> create(std::int64_t width, std::int64_t height, PixelFormat format,
                                         ImagePlane plane, AlphaMode alpha = AlphaMode::Straight);
    static int channels(PixelFormat format);
    int width() const { return width_; }
    int height() const { return height_; }
    PixelFormat format() const { return format_; }
    AlphaMode alphaMode() const { return alpha_; }
    std::int64_t byteCount() const { return std::int64_t(width_) * height_ * channels(format_); }
    std::span<const ImagePlane> planes() const { return {&plane_, 1}; }
    std::span<const std::uint8_t> row(int y) const;
    // Packed, top-down conversion. Reuses the underlying Bytes when possible.
    Bytes pixels(PixelFormat format, AlphaMode alpha = AlphaMode::Straight) const;
    Image& operator=(const Image&) = delete;
    std::shared_ptr<Image> snapshot() const { return std::make_shared<Image>(*this); }
    // Commit a complete frame without changing the identity of the script object.
    void replacePixels(const Image& frame);
    std::uint64_t revision() const { return revision_; }
private:
    Image(int w, int h, PixelFormat format, ImagePlane plane, AlphaMode alpha)
        : width_(w), height_(h), format_(format), alpha_(alpha), plane_(std::move(plane)) {}
    int width_, height_;
    PixelFormat format_;
    AlphaMode alpha_;
    ImagePlane plane_;
    std::uint64_t revision_ = 0;
};

} // namespace fg
