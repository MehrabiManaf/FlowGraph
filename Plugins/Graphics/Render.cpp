// SPDX-License-Identifier: MIT
#include "Graphics.hpp"
#include <thorvg.h>
#include <FlowGraph/Encoding.hpp>
#include <bit>
#include <locale>
#include <sstream>
#include <cmath>
#include <cstring>
#include <mutex>

namespace graphics {
void textOutline(tvg::Shape& shape, const Drawing::Text& command);

namespace {
void check(tvg::Result result) {
    if (result != tvg::Result::Success) throw ScriptError("Could not render the drawing or SVG.");
}

// Synchronous software renderer. ThorVG keeps a process-local loader cache.
struct Engine {
    std::mutex mutex;
    Engine() { check(tvg::Initializer::init(0)); }
    ~Engine() { tvg::Initializer::term(); }
};
Engine& engine() {
    static Engine instance;
    return instance;
}

template<class T> auto makePaint() {
    auto* object = T::gen();
    if (!object) throw ScriptError("Cannot allocate paint.");
    object->ref();
    const auto release = [](T* paint) { paint->unref(); };
    return std::unique_ptr<T, decltype(release)>(object, release);
}

class Raster {
    int w_, h_;
    std::vector<std::uint32_t> pixels_;
    std::unique_ptr<tvg::SwCanvas> canvas_{tvg::SwCanvas::gen()};
    bool pending_ = false;
public:
    Raster(int w, int h, Color bg) : w_(w), h_(h), pixels_(pixelCount(w, h)) {
        if (!canvas_) throw ScriptError("Cannot allocate a canvas.");
        check(canvas_->target(pixels_.data(), w, w, h, tvg::ColorSpace::ABGR8888));
        if (bg.alpha) draw(Drawing::Box{0, 0, float(w), float(h), 0, {bg}, {{}, 0}});
    }
    Drawing::Transform transform{};
    void submit(tvg::Paint* paint, Drawing::Transform local = {}) {
        if (transform != Drawing::Transform{} || local != Drawing::Transform{}) {
            const auto m = transform * local;
            check(paint->transform({m.xx, m.xy, m.dx, m.yx, m.yy, m.dy, 0, 0, 1}));
        }
        check(canvas_->add(paint));
        pending_ = true;
    }
    void draw(const Drawing::Text& text) {
        auto shape = makePaint<tvg::Shape>();
        textOutline(*shape, text);
        check(shape->fill(text.color.red, text.color.green, text.color.blue, text.color.alpha));
        submit(shape.get());
    }
    void draw(const Drawing::Picture& v) {
        auto pic = makePaint<tvg::Picture>();
        const auto& image = *v.image;
        const auto count = pixelCount(image.width(), image.height());
        const auto bytes = image.pixels(PixelFormat::RGBA8, AlphaMode::Premultiplied);
        std::vector<std::uint32_t> aligned(count);
        std::memcpy(aligned.data(), bytes.data(), bytes.size());
        check(pic->load(aligned.data(), image.width(), image.height(), tvg::ColorSpace::ABGR8888, true));
        submit(pic.get(), {v.width / image.width(), 0, v.x, 0, v.height / image.height(), v.y});
    }
    template<class T> void draw(const T& v) {
        auto s = makePaint<tvg::Shape>();
        Pen stroke;
        if constexpr (std::is_same_v<T, Drawing::Line>) {
            check(s->moveTo(v.x1, v.y1));
            check(s->lineTo(v.x2, v.y2));
            check(s->strokeCap(tvg::StrokeCap::Round));
            stroke = v.pen;
        } else {
            if constexpr (std::is_same_v<T, Drawing::Box>)
                check(s->appendRect(v.x, v.y, v.width, v.height, v.radius, v.radius));
            else if constexpr (std::is_same_v<T, Drawing::Path>) {
                check(s->moveTo(float(v.points[0].x), float(v.points[0].y)));
                for (std::size_t i = 1; i < v.points.size(); ++i)
                    check(s->lineTo(float(v.points[i].x), float(v.points[i].y)));
                if (v.closed) check(s->close());
                check(s->strokeCap(tvg::StrokeCap::Round));
            } else check(s->appendCircle(v.x, v.y, v.rx, v.ry));
            auto c = v.fill.color;
            check(s->fill(c.red, c.green, c.blue, c.alpha));
            if constexpr (std::is_same_v<T, Drawing::Path>) stroke = v.pen;
            else stroke = v.border;
        }
        if (stroke.width > 0) {
            const auto c = stroke.color;
            check(s->strokeWidth(stroke.width));
            check(s->strokeFill(c.red, c.green, c.blue, c.alpha));
        }
        submit(s.get());
    }
    Picture finish(const Image* base) {
        if (pending_) {
            // The freshly allocated target is already zeroed.
            check(canvas_->draw(false));
            check(canvas_->sync());
        }
        // Composite only the affected pixels. Preserve even transparent RGB
        // bytes outside the overlay when editing a straight-alpha source.
        std::string output = base ? base->pixels(PixelFormat::RGBA8).str() : std::string(pixels_.size() * 4, '\0');
        auto* dest = reinterpret_cast<std::uint8_t*>(output.data());
        auto composite = [](std::uint8_t* rgba, std::uint32_t pixel) {
            const auto a = pixel >> 24;
            if (a == 255) {
                rgba[0] = std::uint8_t(pixel);
                rgba[1] = std::uint8_t(pixel >> 8);
                rgba[2] = std::uint8_t(pixel >> 16);
                rgba[3] = 255;
            } else if (a) {
                const auto behind = rgba[3] * (255 - a);
                const auto total = a * 255 + behind;
                for (int i = 0; i < 3; ++i) {
                    const auto channel = (pixel >> (8 * i)) & 255u;
                    rgba[i] = std::uint8_t(std::min(255u, (channel * 65025 + rgba[i] * behind + total / 2) / total));
                }
                rgba[3] = std::uint8_t((total + 127) / 255);
            }
        };
        // Classify actual coverage, independent of shape, clipping and
        // antialiasing. Only little-endian ABGR words are already RGBA bytes.
        std::size_t offset = 0;
        if constexpr (std::endian::native == std::endian::little) {
            for (; offset + 4 <= pixels_.size(); offset += 4, dest += 16) {
                const auto* p = pixels_.data() + offset;
                if (((p[0] | p[1] | p[2] | p[3]) >> 24) == 0) continue;
                if (((p[0] & p[1] & p[2] & p[3]) >> 24) == 255) {
                    std::memcpy(dest, p, 16);
                    continue;
                }
                for (int i = 0; i < 4; ++i) composite(dest + 4 * i, p[i]);
            }
        }
        for (; offset < pixels_.size(); ++offset, dest += 4) composite(dest, pixels_[offset]);
        return Image::create(w_, h_, PixelFormat::RGBA8, {Bytes(std::move(output))});
    }
};
}

Picture decodeSvg(std::string_view source) {
    std::lock_guard lock(engine().mutex);
    auto svg = makePaint<tvg::Picture>();
    check(svg->load(source.data(), static_cast<std::uint32_t>(source.size()), "svg", nullptr, true));
    float w = 0, h = 0;
    check(svg->size(&w, &h));
    if (!(w > 0 && h > 0 && w <= 65535 && h <= 65535)) throw ScriptError("Invalid SVG dimensions.");
    Raster target(int(std::ceil(w)), int(std::ceil(h)), {0, 0, 0, 0});
    target.submit(svg.get());
    return target.finish(nullptr);
}

Picture render(const Drawing& drawing, int width, int height, Color bg, const Image* base) {
    std::lock_guard lock(engine().mutex);
    Raster target(width, height, bg);
    if (base && (width != base->width() || height != base->height())) {
        target.draw(Drawing::Picture{0, 0, float(base->width()), float(base->height()), base->snapshot()});
        base = nullptr;
    }
    for (const auto& entry : drawing.entries()) {
        target.transform = entry.transform;
        const auto& m = entry.transform;
        if (m.xx*m.yy == m.xy*m.yx) continue;
        std::visit([&](const auto& value) { target.draw(value); }, entry.shape);
    }
    return target.finish(base);
}
// SVG remains a vector export, independent of the raster image format.
// Only numeric attributes and freshly encoded data URIs enter the document.
std::string exportSvg(const Drawing& drawing, std::int64_t width, std::int64_t height) {
    if (width <= 0 || height <= 0) throw ScriptError("SVG dimensions must be positive.");
    std::ostringstream xml;
    xml.imbue(std::locale::classic());
    xml.precision(9);
    xml << "<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink' width='"
        << width << "' height='" << height << "' viewBox='0 0 " << width << " " << height << "'>";
    const auto paint = [&](const char* attr, Color c) {
        xml << ' ' << attr << "='rgb(" << int(c.red) << ',' << int(c.green) << ',' << int(c.blue) << ")'";
        if (c.alpha != 255) xml << ' ' << attr << "-opacity='" << c.alpha / 255.0 << "'";
    };
    const auto stroke = [&](Pen pen) {
        if (pen.width <= 0) return;
        paint("stroke", pen.color);
        xml << " stroke-width='" << pen.width << "'";
    };
    if (const auto& base = drawing.background())
        xml << "<image width='" << base->width() << "' height='" << base->height()
            << "' xlink:href='data:image/png;base64," << base64Encode(encode(*base, "png", 90).view()) << "'/>";
    for (const auto& entry : drawing.entries()) {
        const auto& m = entry.transform;
        if (m != Drawing::Transform{})
            xml << "<g transform='matrix(" << m.xx << ' ' << m.yx << ' ' << m.xy << ' ' << m.yy
                << ' ' << m.dx << ' ' << m.dy << ")'>";
        std::visit([&](const auto& v) {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, Drawing::Line>) {
                xml << "<line x1='" << v.x1 << "' y1='" << v.y1 << "' x2='" << v.x2 << "' y2='" << v.y2
                    << "' stroke-linecap='round'";
                stroke(v.pen);
            } else if constexpr (std::is_same_v<T, Drawing::Path>) {
                xml << (v.closed ? "<polygon" : "<polyline") << " points='";
                for (auto point : v.points) xml << point.x << ',' << point.y << ' ';
                xml << "'";
                paint("fill", v.fill.color);
                stroke(v.pen);
            } else if constexpr (std::is_same_v<T, Drawing::Text>) {
                // Export the actual shaped outlines so zoom and font availability do not affect the result.
                std::lock_guard lock(engine().mutex);
                auto shape = makePaint<tvg::Shape>();
                textOutline(*shape, v);
                const tvg::PathCommand* commands = nullptr;
                const tvg::Point* points = nullptr;
                std::uint32_t count = 0, pointCount = 0, index = 0;
                check(shape->path(&commands, &count, &points, &pointCount));
                if (!count) return;
                xml << "<path d='";
                for (std::uint32_t i = 0; i < count; ++i) {
                    const auto command = commands[i];
                    if (command == tvg::PathCommand::Close) { xml << "Z"; continue; }
                    xml << (command == tvg::PathCommand::MoveTo ? "M" : command == tvg::PathCommand::LineTo ? "L" : "C");
                    const int n = command == tvg::PathCommand::CubicTo ? 3 : 1;
                    for (int j = 0; j < n; ++j) {
                        if (index >= pointCount) throw ScriptError("Invalid text outline.");
                        const auto point = points[index++];
                        xml << point.x << ',' << point.y << ' ';
                    }
                }
                xml << "'";
                paint("fill", v.color);
            } else if constexpr (std::is_same_v<T, Drawing::Picture>) {
                xml << "<image x='" << v.x << "' y='" << v.y << "' width='" << v.width << "' height='" << v.height
                    << "' preserveAspectRatio='none' xlink:href='data:image/png;base64,"
                    << base64Encode(encode(*v.image, "png", 90).view()) << "'";
            } else {
                if constexpr (std::is_same_v<T, Drawing::Box>)
                    xml << "<rect x='" << v.x << "' y='" << v.y << "' width='" << v.width << "' height='" << v.height
                        << "' rx='" << v.radius << "'";
                else xml << "<ellipse cx='" << v.x << "' cy='" << v.y << "' rx='" << v.rx << "' ry='" << v.ry << "'";
                paint("fill", v.fill.color);
                stroke(v.border);
            }
            xml << "/>";
        }, entry.shape);
        if (m != Drawing::Transform{}) xml << "</g>";
    }
    xml << "</svg>";
    return std::move(xml).str();
}
} // namespace graphics
