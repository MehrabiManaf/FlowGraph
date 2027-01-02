// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraph/SharedTypes/Image.hpp>
#include <FlowGraph/SharedTypes/Geometry.hpp>
#include <FlowGraph/SharedTypes/Font.hpp>
#include <variant>
#include <mutex>

namespace fg {

// Ordered commands in logical coordinates. Copying a Drawing freezes its
// current contents until the copy or the original is edited.
class FG_CORE_EXPORT Drawing {
public:
    static constexpr std::uint32_t contractVersion = 3;
    // Row-major 2D affine matrix acting on column vectors. Stored with each
    // entry so changes to the painter only affect subsequent commands.
    struct Transform {
        float xx = 1, xy = 0, dx = 0, yx = 0, yy = 1, dy = 0;
        friend bool operator==(const Transform&, const Transform&) = default;
        Transform operator*(Transform r) const {
            return {xx*r.xx + xy*r.yx, xx*r.xy + xy*r.yy, xx*r.dx + xy*r.dy + dx,
                    yx*r.xx + yy*r.yx, yx*r.xy + yy*r.yy, yx*r.dx + yy*r.dy + dy};
        }
    };
    struct Line {
        float x1, y1, x2, y2;
        Pen pen;
        friend bool operator==(const Line&, const Line&) = default;
    };
    struct Box {
        float x, y, width, height, radius;
        Brush fill;
        Pen border;
        friend bool operator==(const Box&, const Box&) = default;
    };
    struct Ellipse {
        float x, y, rx, ry;
        Brush fill;
        Pen border;
        friend bool operator==(const Ellipse&, const Ellipse&) = default;
    };
    struct Picture {
        float x, y, width, height;
        std::shared_ptr<const Image> image;
        friend bool operator==(const Picture&, const Picture&) = default;
    };
    struct Path {
        std::vector<Point2D> points;
        Pen pen;
        Brush fill;
        bool closed;
        friend bool operator==(const Path&, const Path&) = default;
    };
    struct Text {
        float x, y;
        std::string content;
        Font font;
        Color color;
        friend bool operator==(const Text&, const Text&) = default;
    };
    using Shape = std::variant<Line, Box, Ellipse, Picture, Path, Text>;
    struct Entry {
        std::string key;
        Shape shape;
        Transform transform{};
    };
    // Empty keys always append. Reusing a key preserves the command's z order.
    bool set(std::string key, Shape shape);
    bool set(std::string key, Shape shape, Transform transform);
    bool remove(const std::string& key);
    bool clear();
    std::span<const Entry> entries() const;
    std::int64_t count() const;
    bool sharesStorageWith(const Drawing& other) const { return data_ == other.data_ && background_ == other.background_; }
    static std::shared_ptr<Drawing> create();
    static std::shared_ptr<Drawing> onImage(const Image& image);
    const std::shared_ptr<const Image>& background() const { return background_; }
    std::shared_ptr<Drawing> duplicate() const;

private:
    friend class Painter;
    std::shared_ptr<const Image> background_;
    struct Data;
    std::shared_ptr<Data> data_;
    Data& write();
};

// A painter records keyed commands. UI consumers take a cheap immutable
// snapshot when draining their update queue, never once per shape.
class FG_CORE_EXPORT Painter {
public:
    virtual ~Painter() = default;
    void setTransform(Drawing::Transform transform, bool combine = false);
    void draw(std::string key, Drawing::Shape shape);
    void remove(const std::string& key);
    void clear();
    Drawing snapshot() const;
    std::int64_t count() const;
protected:
    virtual void changed() {}
    void setBackground(std::shared_ptr<const Image> image);
    void finish();
private:
    mutable std::mutex mutex_;
    Drawing drawing_;
    Drawing::Transform transform_;
    bool finished_ = false;
    void checkActive() const;
};
} // namespace fg
