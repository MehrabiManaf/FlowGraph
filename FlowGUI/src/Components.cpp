// SPDX-License-Identifier: GPL-3.0-only
#include "ControlSupport.hpp"
#include "FileIo.hpp"
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Canvas.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <cmath>
#include <filesystem>

namespace flowgui {
std::vector<std::string> pluginComponents(const fg::Runtime& runtime) {
    namespace fs = std::filesystem;
    std::vector<std::string> found;
    for (size_t i = 0; i < runtime.loadedPlugins().size(); ++i) {
        const auto folder = fg::file::path(runtime.loadedPluginFiles()[i]).replace_extension(".controls");
        std::error_code error;
        for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
            const auto& path = it->path();
            if (path.extension() == ".flowui" && it->is_regular_file(error))
                found.push_back("plugin:" + runtime.loadedPlugins()[i] + "/" + fg::file::utf8(path.filename()));
        }
    }
    std::ranges::sort(found);
    return found;
}

namespace controls {
ControlType componentType() {
    return {.type = "UserControl", .events = {{"Message", {{"Message", "string"}}}, {"Exited", {{"Code", "int"}}}},
        .create = [](const FormItem& item, FormEvent fire) {
            auto slot = std::make_unique<ComponentView>();
            slot->setStretch(1);
            slot->setMinimumSize({120, 56});
            if (!fire) {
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
struct Shape {
    enum Kind { Box, Circle, Line } kind;
    float x, y, a, b;
    std::optional<glw::Color> color;
};

float coordinate(double number) {
    if (!std::isfinite(number) || std::abs(number) > 1e8) throw fg::ScriptError("Invalid canvas coordinate.");
    return static_cast<float>(number);
}

class Drawing final : public glw::Canvas {
public:
    explicit Drawing(const FormItem& item, FormEvent fire) : fire_(std::move(fire)) {
        setMinimumSize({120, 100});
        setStretch(1);
        setGridVisible(ControlSettings(item)["grid"].asBool());
        setOnContextRequested([this](glw::Point point) { emit(fire_, "Context Requested", {double(point.x), double(point.y)}); });
    }
    void draw(std::string key, Shape shape) {
        if (key.empty()) key = "Shape";
        if (!shapes_.contains(key)) order_.push_back(key);
        shapes_.insert_or_assign(std::move(key), shape);
        invalidatePaint();
    }
    void remove(std::string key) {
        if (key.empty()) key = "Shape";
        if (!shapes_.erase(key)) return;
        std::erase(order_, key);
        invalidatePaint();
    }
    void clear() {
        shapes_.clear();
        order_.clear();
        invalidatePaint();
    }
    std::int64_t count() const { return std::int64_t(order_.size()); }
private:
    void onMouse(glw::MouseEvent& event) override {
        if (event.type == glw::MouseEventType::Press && event.button == glw::platform::MouseButton::Left) {
            const auto at = toCanvas(event.position);
            event.handled = true;
            emit(fire_, "Pressed", {double(at.x), double(at.y)});
        } else Canvas::onMouse(event);
    }
    void paintUnderItems(glw::PaintContext& context) override {
        for (const auto& key : order_) {
            const auto& shape = shapes_.at(key);
            const auto ink = shape.color.value_or(context.ui.theme.palette.accent);
            const glw::Point start{shape.x, shape.y};
            if (shape.kind == Shape::Box) context.painter.fillRect({shape.x, shape.y, shape.a, shape.b}, ink);
            else if (shape.kind == Shape::Circle) context.painter.fillCircle(start, shape.a, ink);
            else context.painter.drawLine(start, {shape.a, shape.b}, 2, ink);
        }
    }
    FormEvent fire_;
    std::map<std::string, Shape> shapes_;
    std::vector<std::string> order_;
};
}

ControlType canvasType() {
    using Entry = std::pair<std::string, Shape>;
    return {.type = "Canvas", .events = {{"Pressed", {{"X", "float"}, {"Y", "float"}}},
                                        {"Context Requested", {{"X", "float"}, {"Y", "float"}}}},
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<Drawing>(item, std::move(fire)); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<Drawing> cmd{reg, id, widget, dispatch, "FormCanvas"};
            const auto draw = +[](Drawing& view, Entry entry) { view.draw(std::move(entry.first), entry.second); };
            cmd.validated("Draw Rectangle", {"Key", "X", "Y", "Width", "Height", "Color"},
                +[](std::string key, double x, double y, double w, double h, std::string color) {
                    return Entry{std::move(key), {Shape::Box, coordinate(x), coordinate(y), std::abs(coordinate(w)), std::abs(coordinate(h)), parseColor(color)}};
                }, draw);
            cmd.validated("Draw Circle", {"Key", "X", "Y", "Radius", "Color"},
                +[](std::string key, double x, double y, double radius, std::string color) {
                    return Entry{std::move(key), {Shape::Circle, coordinate(x), coordinate(y), std::abs(coordinate(radius)), 0, parseColor(color)}};
                }, draw);
            cmd.validated("Draw Line", {"Key", "X1", "Y1", "X2", "Y2", "Color"},
                +[](std::string key, double x, double y, double x2, double y2, std::string color) {
                    return Entry{std::move(key), {Shape::Line, coordinate(x), coordinate(y), coordinate(x2), coordinate(y2), parseColor(color)}};
                }, draw);
            cmd.add("Remove Shape", {"Key"}, +[](Drawing& view, std::string key) { view.remove(std::move(key)); });
            cmd.add("Clear", {}, +[](Drawing& view) { view.clear(); });
            cmd.add("Set Zoom", {"Zoom"}, +[](Drawing& view, double zoom) { if (std::isfinite(zoom) && zoom > 0) view.setZoom(float(zoom)); });
            cmd.add("Reset View", {}, +[](Drawing& view) { view.setZoom(1); view.setOrigin({}); });
            cmd.read("Get Zoom", {}, +[](const Drawing& view) { return double(view.zoom()); });
            cmd.read("Get Shape Count", {}, +[](const Drawing& view) { return view.count(); });
        },
        .properties = {{"grid", "Grid", true}},
        .targetType = "FormCanvas", .targetLabel = "Canvas", .target = makeTarget<TypedControlReference<Drawing>>};
}
} // namespace controls
} // namespace flowgui
