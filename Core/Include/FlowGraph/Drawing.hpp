// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraph/Image.hpp>
#include <optional>
#include <span>

namespace fg {

// A drawing is independent of any window or renderer. Copying captures the
// current contents and shares storage until either copy changes.
class FG_CORE_EXPORT Drawing {
public:
    struct FG_CORE_EXPORT Shape {
        enum class Kind { Rectangle, Circle, Line, Image };
        Kind kind;
        float x, y;
        // Width and height, radius and zero, or the line's end point.
        float a, b;
        std::optional<std::uint32_t> rgb;
        std::shared_ptr<const Image> image;
        static Shape rectangle(double x, double y, double width, double height, std::string_view color);
        static Shape circle(double x, double y, double radius, std::string_view color);
        static Shape line(double x1, double y1, double x2, double y2, std::string_view color);
        static Shape picture(double x, double y, double width, double height, std::shared_ptr<const Image> image);
        friend bool operator==(const Shape&, const Shape&) = default;
    };
    struct Entry {
        std::string key;
        Shape shape;
    };

    // Drawing the same key again replaces it in place, keeping the paint order.
    bool set(std::string key, Shape shape);
    bool remove(const std::string& key);
    bool clear();
    std::span<const Entry> entries() const;
    std::int64_t count() const;
    bool sharesStorageWith(const Drawing& other) const { return data_ == other.data_; }
    // A canvas supplies its current accent when capturing a drawing for export.
    void setExportAccent(std::string_view color);
    // Transparent SVG. Zero dimensions extend from the origin to the content.
    std::shared_ptr<Image> toImage(std::int64_t width, std::int64_t height) const;

private:
    struct Data;
    std::shared_ptr<Data> data_;
    std::uint32_t exportAccent_ = 0x2385D9;
    Data& write();
};

} // namespace fg
