// SPDX-License-Identifier: GPL-3.0-only
#include "ControlSupport.hpp"
#include "ControlFont.hpp"
#include <GLWidgets/Core/Error.hpp>
#include <GLWidgets/Text/TextLayout.hpp>
#include <FlowGraph/SharedTypes/Drawing.hpp>
#include <array>
#include <atomic>
#include <numbers>
#include <GLWidgets/Widgets/ImageView.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Canvas.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <cmath>

namespace flowgui {
namespace controls {
ControlType componentType() {
    return {.type = "UserControl", .events = {{"Message", {{"Message", "string"}}}, {"Exited", {{"Code", "int"}}}},
        .create = [](const FormItem& item, FormEvent fire) {
            auto slot = std::make_unique<ComponentView>();
            slot->setClipsChildren(true);
            if (!fire) {
                slot->setMinimumSize({120, 56});
                const auto path = item.control()->properties["source"].asString();
                auto text = path.empty() ? glw::tr("Choose a form") : glw::LocalizedText(path);
                slot->add(std::make_unique<glw::Label>(glw::Label::Props{.text = std::move(text), .elide = true}));
            }
            return slot;
        },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<ComponentView> cmd{reg, id, widget, dispatch, "FormUserControl"};
            cmd.add("Send Message", {"Message"}, +[](ComponentView& slot, std::string message) {
                if (slot.send) slot.send(std::move(message));
            });
        },
        .properties = {{"source", "Form path", ""}},
        .targetType = "FormUserControl", .targetLabel = "User Control", .target = makeTarget<TypedControlReference<ComponentView>>};
}

namespace {
class DrawingCanvas final : public glw::Canvas {
public:
    explicit DrawingCanvas(const FormItem& item, FormEvent fire) : fire_(std::move(fire)) {
        setMinimumSize({120, 100});
        setStretch(1);
        setGridVisible(ControlSettings(item)["grid"].asBool());
        setOnContextRequested([this](glw::Point point) { emit(fire_, "Context Requested", {fg::pointText({point.x, point.y})}); });
    }
    void setDrawing(fg::Drawing drawing) {
        if (drawing_.sharesStorageWith(drawing)) return;
        drawing_ = std::move(drawing);
        invalidatePaint();
    }
private:
    void onMouse(glw::MouseEvent& event) override {
        if (event.type == glw::MouseEventType::Press && event.button == glw::platform::MouseButton::Left) {
            const auto at = toCanvas(event.position);
            event.handled = true;
            emit(fire_, "Pressed", {fg::pointText({at.x, at.y})});
        } else Canvas::onMouse(event);
    }
    void onRootChanged() override {
        captions_.clear();
        Canvas::onRootChanged();
        for (auto& [image, cached] : pictures_) cached.picture.releaseTexture();
    }
    static glw::Color ink(fg::Color c) {
        return {c.red / 255.f, c.green / 255.f, c.blue / 255.f, c.alpha / 255.f};
    }
    void paintImage(glw::PaintContext& context, const std::shared_ptr<const fg::Image>& image, glw::Rect rect) {
        auto [it, added] = pictures_.try_emplace(image);
        auto& cached = it->second;
        if (added) {
            const auto pixels = image->pixels(fg::PixelFormat::RGBA8, fg::AlphaMode::Premultiplied);
            cached.picture.setPixels({image->width(), image->height()}, {pixels.data(), pixels.size()});
        }
        cached.used = true;
        cached.picture.draw(context, rect);
    }
    void paintUnderItems(glw::PaintContext& context) override {
        using Drawing = fg::Drawing;
        auto& p = context.painter;
        if (const auto& base = drawing_.background())
            paintImage(context, base, {0, 0, float(base->width()), float(base->height())});
        std::size_t caption = 0;
        const auto drawShape = [&](const Drawing::Entry& entry) {
            std::visit([&](const auto& s) {
                using T = std::decay_t<decltype(s)>;
                if constexpr (std::is_same_v<T, Drawing::Text>) {
                    // Keep shaping independent of pan/zoom. GLWidgets selects glyphs at the current view scale.
                    if (caption == captions_.size()) captions_.emplace_back();
                    auto& cached = captions_[caption++];
                    if (!cached.layout || cached.font != s.font || cached.layout->text() != s.content) {
                        const glw::text::Font* face;
                        try { face = &context.ui.fonts.resolve(fontSpec(s.font)); }
                        catch (const glw::Error&) { face = &context.ui.fonts.defaultFont(); }
                        glw::text::TextStyle style{{face}, s.font.size > 0 ? float(s.font.size) : 16.f};
                        cached.layout = std::make_unique<glw::text::TextLayout>(s.content, style);
                        cached.font = s.font;
                    }
                    context.drawText(*cached.layout, {s.x, s.y}, ink(s.color));
                } else if constexpr (std::is_same_v<T, Drawing::Picture>)
                    paintImage(context, s.image, {s.x, s.y, s.width, s.height});
                else if constexpr (std::is_same_v<T, Drawing::Line>)
                    p.drawLine({s.x1, s.y1}, {s.x2, s.y2}, s.pen.width, ink(s.pen.color));
                else if constexpr (std::is_same_v<T, Drawing::Box>) {
                    const glw::Rect box{s.x, s.y, s.width, s.height};
                    p.fillRoundedRect(box, s.radius, ink(s.fill.color));
                    if (s.border.width > 0) p.strokeRoundedRect(box, s.radius, s.border.width, ink(s.border.color));
                } else if constexpr (std::is_same_v<T, Drawing::Path>) {
                    auto& points = pathScratch_;
                    points.clear();
                    points.reserve(s.points.size());
                    for (const auto& pt : s.points) points.push_back({float(pt.x), float(pt.y)});
                    if (s.closed) {
                        p.fillConvexPolygon(points, ink(s.fill.color));
                        if (s.pen.width > 0) p.drawPolygon(points, s.pen.width, ink(s.pen.color));
                    } else p.drawPolyline(points, s.pen.width, ink(s.pen.color));
                } else if (s.rx == s.ry) {
                    p.fillCircle({s.x, s.y}, s.rx, ink(s.fill.color));
                    if (s.border.width > 0) p.strokeCircle({s.x, s.y}, s.rx, s.border.width, ink(s.border.color));
                } else {
                    static const auto circle = [] {
                        std::array<glw::Point, 96> unit;
                        for (std::size_t i = 0; i < unit.size(); ++i) {
                            const auto angle = 2 * std::numbers::pi_v<float> * float(i) / float(unit.size());
                            unit[i] = {std::cos(angle), std::sin(angle)};
                        }
                        return unit;
                    }();
                    auto points = circle;
                    for (auto& pt : points) pt = {s.x + s.rx * pt.x, s.y + s.ry * pt.y};
                    p.fillConvexPolygon(points, ink(s.fill.color));
                    if (s.border.width > 0) p.drawPolygon(points, s.border.width, ink(s.border.color));
                }
            }, entry.shape);
        };
        auto entries = drawing_.entries();
        while (!entries.empty()) {
            const auto& m = entries.front().transform;
            if (m == Drawing::Transform{}) {
                drawShape(entries.front());
                entries = entries.subspan(1);
                continue;
            }
            // One clip conversion and vertex pass per consecutive transform.
            // Retain painter order even when distant shapes share a matrix.
            std::size_t count = 1;
            while (count < entries.size() && entries[count].transform == m) ++count;
            const auto group = entries.first(count);
            entries = entries.subspan(count);
            const auto draw = [&] {
                for (const auto& entry : group) drawShape(entry);
            };
            if (m.xy == 0 && m.yx == 0 && m.xx == m.yy && m.xx > 0) {
                p.pushTransform({m.xx, {m.dx, m.dy}});
                draw();
                p.popTransform();
            } else p.drawAffine({m.xx, m.xy, m.dx, m.yx, m.yy, m.dy}, draw);
        }
        captions_.resize(caption);
        for (auto it = pictures_.begin(); it != pictures_.end();) {
            if (!it->second.used) it = pictures_.erase(it);
            else { it->second.used = false; ++it; }
        }
    }
    struct Caption {
        fg::Font font;
        std::unique_ptr<glw::text::TextLayout> layout;
    };
    std::vector<Caption> captions_;
    struct CachedPicture {
        glw::Picture picture;
        bool used = false;
    };
    FormEvent fire_;
    std::vector<glw::Point> pathScratch_;
    fg::Drawing drawing_;
    std::map<std::shared_ptr<const fg::Image>, CachedPicture> pictures_;
};

// Script commands accumulate on the worker. One UI callback pulls the latest
// scene, so a burst of edits neither copies each intermediate scene nor draws it.
class CanvasTarget final : public ControlReference, public fg::Painter, public std::enable_shared_from_this<CanvasTarget> {
public:
    using ControlReference::ControlReference;
    void background(std::shared_ptr<fg::Image> image) { setBackground(image ? image->snapshot() : nullptr); }
private:
    std::atomic<bool> posted_ = false;
    void changed() override {
        if (posted_.exchange(true)) return;
        update<DrawingCanvas>([weak = weak_from_this()](DrawingCanvas& view) {
            if (auto target = weak.lock()) {
                target->posted_.store(false);
                view.setDrawing(target->snapshot());
            }
        });
    }
};
}

ControlType canvasType() {
    return {.type = "Canvas", .events = {{"Pressed", {{"Position", "Point2D"}}},
                                        {"Context Requested", {{"Position", "Point2D"}}}},
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<DrawingCanvas>(item, std::move(fire)); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<DrawingCanvas, CanvasTarget> cmd{reg, id, widget, dispatch, "FormCanvas"};
            cmd.methods->base<fg::Painter>()
                .method("Set Background Image", &CanvasTarget::background, {"Image"})
                .method("Clear Background", [](CanvasTarget& canvas) { canvas.background({}); });
            cmd.add("Set Zoom", {"Zoom"}, +[](DrawingCanvas& view, double zoom) { if (std::isfinite(zoom) && zoom > 0) view.setZoom(float(zoom)); });
            cmd.add("Reset View", {}, +[](DrawingCanvas& view) { view.setZoom(1); view.setOrigin({}); });
            cmd.read("Get Zoom", {}, +[](const DrawingCanvas& view) { return double(view.zoom()); });
        },
        .properties = {{"grid", "Grid", true}},
        .targetType = "FormCanvas", .targetLabel = "Canvas", .target = makeTarget<CanvasTarget>};
}
} // namespace controls
} // namespace flowgui
