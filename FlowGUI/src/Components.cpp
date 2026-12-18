// SPDX-License-Identifier: GPL-3.0-only
#include "ControlSupport.hpp"
#include "FileIo.hpp"
#include "DrawingCommands.hpp"
#include <GLWidgets/Widgets/ImageView.hpp>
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
class DrawingCanvas final : public glw::Canvas {
public:
    explicit DrawingCanvas(const FormItem& item, FormEvent fire) : fire_(std::move(fire)) {
        setMinimumSize({120, 100});
        setStretch(1);
        setGridVisible(ControlSettings(item)["grid"].asBool());
        setOnContextRequested([this](glw::Point point) { emit(fire_, "Context Requested", {double(point.x), double(point.y)}); });
    }
    void draw(std::string key, fg::Drawing::Shape shape) {
        if (drawing_.set(std::move(key), std::move(shape))) invalidatePaint();
    }
    void remove(const std::string& key) {
        if (drawing_.remove(key)) invalidatePaint();
    }
    void clear() {
        if (!drawing_.clear()) return;
        pictures_.clear();
        invalidatePaint();
    }
    std::int64_t count() const { return drawing_.count(); }
    std::shared_ptr<fg::Drawing> snapshot() const {
        auto drawing = std::make_shared<fg::Drawing>(drawing_);
        if (const auto* ui = context()) drawing->setExportAccent(rgbText(ui->theme.palette.accent));
        return drawing;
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
            emit(fire_, "Pressed", {double(at.x), double(at.y)});
        } else Canvas::onMouse(event);
    }
    void onRootChanged() override {
        Canvas::onRootChanged();
        for (auto& [image, cached] : pictures_) cached.picture.releaseTexture();
    }
    void paintUnderItems(glw::PaintContext& context) override {
        using Kind = fg::Drawing::Shape::Kind;
        for (const auto& entry : drawing_.entries()) {
            const auto& s = entry.shape;
            if (s.kind == Kind::Image) {
                auto [it, added] = pictures_.try_emplace(s.image);
                auto& cached = it->second;
                if (added) cached.picture.load(s.image->bytes().view());
                cached.used = true;
                cached.picture.draw(context, {s.x, s.y, s.a, s.b});
                continue;
            }
            auto ink = context.ui.theme.palette.accent;
            if (s.rgb) {
                const auto value = *s.rgb;
                ink = {((value >> 16) & 255) / 255.f, ((value >> 8) & 255) / 255.f, (value & 255) / 255.f};
            }
            if (s.kind == Kind::Rectangle) context.painter.fillRect({s.x, s.y, s.a, s.b}, ink);
            else if (s.kind == Kind::Circle) context.painter.fillCircle({s.x, s.y}, s.a, ink);
            else context.painter.drawLine({s.x, s.y}, {s.a, s.b}, 2, ink);
        }
        for (auto it = pictures_.begin(); it != pictures_.end();) {
            if (!it->second.used) it = pictures_.erase(it);
            else { it->second.used = false; ++it; }
        }
    }
    struct CachedPicture {
        glw::Picture picture;
        bool used = false;
    };
    FormEvent fire_;
    fg::Drawing drawing_;
    std::map<std::shared_ptr<const fg::Image>, CachedPicture> pictures_;
};
}

ControlType canvasType() {
    using Target = TypedControlReference<DrawingCanvas>;
    return {.type = "Canvas", .events = {{"Pressed", {{"X", "float"}, {"Y", "float"}}},
                                        {"Context Requested", {{"X", "float"}, {"Y", "float"}}}},
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<DrawingCanvas>(item, std::move(fire)); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<DrawingCanvas> cmd{reg, id, widget, dispatch, "FormCanvas"};
            fg::bindDrawingCommands(*cmd.methods, [](Target& target, std::string key, fg::Drawing::Shape shape) {
                target.update<DrawingCanvas>([key = std::move(key), shape = std::move(shape)](DrawingCanvas& view) mutable {
                    view.draw(std::move(key), std::move(shape));
                });
            });
            cmd.validated("Set Drawing", {"Drawing"}, +[](std::shared_ptr<fg::Drawing> drawing) {
                if (!drawing) throw fg::ScriptError("Set Drawing needs a drawing.");
                return *drawing;
            }, +[](DrawingCanvas& view, fg::Drawing drawing) { view.setDrawing(std::move(drawing)); });
            cmd.read("Get Drawing", {}, +[](const DrawingCanvas& view) { return view.snapshot(); },
                     "Capture the shapes in canvas coordinates without the grid, pan or zoom.");
            cmd.add("Remove Shape", {"Key"}, +[](DrawingCanvas& view, std::string key) { view.remove(key); });
            cmd.add("Clear", {}, +[](DrawingCanvas& view) { view.clear(); });
            cmd.add("Set Zoom", {"Zoom"}, +[](DrawingCanvas& view, double zoom) { if (std::isfinite(zoom) && zoom > 0) view.setZoom(float(zoom)); });
            cmd.add("Reset View", {}, +[](DrawingCanvas& view) { view.setZoom(1); view.setOrigin({}); });
            cmd.read("Get Zoom", {}, +[](const DrawingCanvas& view) { return double(view.zoom()); });
            cmd.read("Get Shape Count", {}, +[](const DrawingCanvas& view) { return view.count(); });
        },
        .properties = {{"grid", "Grid", true}},
        .targetType = "FormCanvas", .targetLabel = "Canvas", .target = makeTarget<Target>};
}
} // namespace controls
} // namespace flowgui
