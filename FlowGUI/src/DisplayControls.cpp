// SPDX-License-Identifier: GPL-3.0-only
#include "ControlSupport.hpp"
#include "FormLayoutView.hpp"
#include <GLWidgets/Widgets/StatusBar.hpp>
#include "FileIo.hpp"
#include <FlowGraph/Encoding.hpp>
#include <FlowGraph/Image.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/ImageView.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

namespace flowgui::controls {
namespace {

class FormImage final : public glw::ImageView {
public:
    FormImage(const FormItem& item, bool designer) : designer_(designer) {
        const ControlSettings settings(item);
        setToolTip(glw::LocalizedText(settings["tooltip"].asString()));
        setFit(static_cast<Fit>(std::clamp<std::int64_t>(settings["fit"].asInt(), 0, 3)));
        const auto position = [&](const char* key) {
            return 0.5f * static_cast<float>(std::clamp<std::int64_t>(settings[key].asInt(1), 0, 2));
        };
        setPosition(position("imageX"), position("imageY"));
        std::string bytes;
        if (const auto& data = settings["image"]["data"]; data.isString() && fg::base64Decode(data.asString(), bytes))
            display(std::make_shared<fg::Image>(fg::Bytes(std::move(bytes))));
    }
    bool display(std::shared_ptr<fg::Image> image) {
        if (!image || !setImage(image->bytes().view())) return false;
        image_ = std::move(image);
        return true;
    }
    std::shared_ptr<fg::Image> image() const { return image_; }
    void clearImage() {
        image_.reset();
        clear();
    }

private:
    void paint(glw::PaintContext& context) override {
        if (!designer_ || !imageSize().empty()) return ImageView::paint(context);
        auto& p = context.painter;
        const auto& palette = context.ui.theme.palette;
        const auto area = contentRect();
        const auto c = area.center();
        p.fillRoundedRect(area, 4, palette.base);
        p.strokeRoundedRect(area.inflated(-1), 4, 1, palette.border);
        if (area.width < 50 || area.height < 40) return;
        p.strokeRoundedRect({c.x - 20, c.y - 14, 40, 28}, 3, 2, palette.mutedText);
        p.fillCircle({c.x + 8, c.y - 5}, 3, palette.accent);
        p.drawLine({c.x - 17, c.y + 8}, {c.x - 6, c.y - 4}, 2, palette.mutedText);
        p.drawLine({c.x - 6, c.y - 4}, {c.x + 6, c.y + 8}, 2, palette.mutedText);
    }
    std::shared_ptr<fg::Image> image_;
    bool designer_;
};

using ImageTarget = TypedControlReference<FormImage>;

std::future<bool> showImage(ImageTarget& target, std::shared_ptr<fg::Image> image) {
    return Commands<FormImage>::invokeOnUi<bool>(target, [image = std::move(image)](FormImage& view) {
        return view.display(image);
    });
}

std::future<bool> showBytes(ImageTarget& target, fg::Bytes bytes) {
    return showImage(target, std::make_shared<fg::Image>(std::move(bytes)));
}

std::future<bool> loadImage(ImageTarget& target, std::string path) {
    // Read on the script thread. Only the widget update needs the UI thread.
    std::ifstream input(fg::file::path(path), std::ios::binary | std::ios::ate);
    const auto length = input.tellg();
    const auto failed = [] {
        std::promise<bool> result;
        result.set_value(false);
        return result.get_future();
    };
    if (length <= 0 || length > 32 * 1024 * 1024) return failed();
    std::string bytes(static_cast<std::size_t>(length), '\0');
    input.seekg(0);
    if (!input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) return failed();
    return showBytes(target, fg::Bytes(std::move(bytes)));
}

class Spacer final : public glw::Widget {
public:
    explicit Spacer(bool designer) : designer_(designer) { setStretch(1); }
private:
    glw::Size measureContent(glw::Size) override { return {16, 16}; }
    void paint(glw::PaintContext& context) override {
        if (!designer_) return;
        const auto& colors = context.ui.theme.palette;
        const auto area = contentRect();
        context.painter.strokeRoundedRect(area.inflated(-1), 3, 1, colors.border);
        const auto c = area.center();
        const bool across = area.width >= area.height;
        const float reach = std::min(24.0f, std::max(area.width, area.height) / 2 - 4);
        if (reach < 5) return;
        const auto at = [=](float x, float y) { return c + (across ? glw::Point{x, y} : glw::Point{y, x}); };
        auto& p = context.painter;
        p.drawLine(at(-reach, 0), at(reach, 0), 1, colors.mutedText);
        for (float d : {-1.0f, 1.0f}) {
            p.drawLine(at(d * reach, 0), at(d * (reach - 4), -4), 1, colors.mutedText);
            p.drawLine(at(d * reach, 0), at(d * (reach - 4), 4), 1, colors.mutedText);
        }
    }
    std::shared_ptr<fg::Image> image_;
    bool designer_;
};

class Separator final : public glw::Widget {
public:
    explicit Separator(const FormItem& item) {
        const ControlSettings props(item);
        direction_ = props["orientation"].asInt();
        thickness_ = static_cast<float>(std::clamp(props["thickness"].asFloat(1), 1.0, 16.0));
    }
private:
    bool vertical() const {
        if (direction_) return direction_ == 2;
        for (auto* owner = parent(); owner; owner = owner->parent()) {
            if (!owner->layout()) continue;
            const auto* stack = dynamic_cast<const glw::StackLayout*>(owner->layout());
            return stack && stack->orientation() == glw::Orientation::Horizontal;
        }
        return false;
    }
    glw::Size measureContent(glw::Size) override {
        const float breadth = std::max(8.0f, thickness_);
        return vertical() ? glw::Size{breadth, 48} : glw::Size{48, breadth};
    }
    void paint(glw::PaintContext& context) override {
        const auto area = contentRect();
        const auto c = area.center();
        const auto& palette = context.ui.theme.palette;
        const auto ink = glw::mix(palette.border, palette.mutedText, 0.35f);
        if (vertical()) context.painter.drawLine({c.x, area.top()}, {c.x, area.bottom()}, std::min(area.width, thickness_), ink);
        else context.painter.drawLine({area.left(), c.y}, {area.right(), c.y}, std::min(area.height, thickness_), ink);
    }
    std::int64_t direction_ = 0;
    float thickness_ = 1;
};
}

const ControlType& splitterType() {
    using Split = FormSplitter;
    static const ControlType type{.type = "Splitter", .events = {{"Resized", {}}},
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<Split> commands{reg, id, widget, dispatch, "FormSplitter"};
            commands.add("Equalize Panes", {}, +[](Split& split) { split.equalize(); });
            commands.read("Get Pane Count", {}, +[](const Split& split) { return std::int64_t(split.children().size()); });
            commands.read("Get Pane Share", {"Index"}, +[](const Split& split, std::int64_t index) {
                const auto weights = split.weights();
                return index >= 0 && std::size_t(index) < weights.size() ? double(weights[std::size_t(index)]) : 0.0;
            }, "Returns the pane's share of the total weight as a percentage. Index starts at zero.");
            commands.change("Set Pane Share", {"Index", "Percent"}, +[](Split& split, std::int64_t index, double percent) {
                if (index < 0 || std::size_t(index) >= split.children().size() || !(percent > 0 && percent < 100))
                    throw fg::ScriptError("Choose a valid pane index and a percentage between 0 and 100.");
                const auto pane = std::size_t(index);
                double rest = 0;
                for (std::size_t i = 0; i < split.children().size(); ++i)
                    if (i != pane) rest += split.children()[i]->stretch();
                if (rest <= 0) return;
                for (std::size_t i = 0; i < split.children().size(); ++i) {
                    auto& child = *split.children()[i];
                    child.setStretch(float(i == pane ? percent : child.stretch() / rest * (100 - percent)));
                }
            }, "Gives one pane a percentage of the room and keeps the proportions of the remaining panes.");
        },
        .targetType = "FormSplitter", .targetLabel = "Splitter", .target = makeTarget<TypedControlReference<Split>>};
    return type;
}

const ControlType& groupBoxType() {
    static const ControlType type{.type = "GroupBox",
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormGroupBox> commands{reg, id, widget, dispatch, "FormGroupBox"};
            commands.add("Set Title", {"Title"}, +[](FormGroupBox& box, std::string text) { box.setTitle(std::move(text)); });
            commands.add("Set Enabled", {"Enabled"}, +[](FormGroupBox& box, bool value) { box.setEnabled(value); });
        },
        .targetType = "FormGroupBox", .targetLabel = "Group Box", .target = makeTarget<TypedControlReference<FormGroupBox>>};
    return type;
}

ControlType statusBarType() {
    using Bar = glw::StatusBar;
    return {.type = "StatusBar",
        .create = [](const FormItem& item, FormEvent) {
            auto bar = std::make_unique<Bar>();
            bar->setText(glw::LocalizedText(item.title));
            return bar;
        },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<Bar> commands{reg, id, widget, dispatch, "FormStatusBar"};
            commands.add("Show Message", {"Text", "Milliseconds"}, +[](Bar& bar, std::string text, std::int64_t ms) {
                bar.showMessage(glw::LocalizedText(std::move(text)), std::chrono::milliseconds(std::clamp<std::int64_t>(ms, 0, 86400000)));
            });
            commands.add("Clear Message", {}, +[](Bar& bar) { bar.clearMessage(); });
            commands.add("Set Text", {"Text"}, +[](Bar& bar, std::string text) { bar.setText(glw::LocalizedText(std::move(text))); });
        },
        .setTitle = [](glw::Widget& view, const std::string& title) { static_cast<Bar&>(view).setText(glw::LocalizedText(title)); },
        .targetType = "FormStatusBar", .targetLabel = "Status Bar", .target = makeTarget<TypedControlReference<Bar>>};
}

ControlType imageType() {
    return {.type = "Image",
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<FormImage>(item, !fire); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormImage> commands{reg, id, widget, dispatch, "FormImage"};
            commands.methods->method("Load Image", loadImage, {"Path"}).describe("Loads a PNG, JPEG or SVG file and returns whether it succeeded.");
            commands.methods->method("Set Image", showImage, {"Image"}).describe("Displays an Image from Core and returns whether decoding succeeded.");
            commands.read("Get Image", {}, +[](const FormImage& view) { return view.image(); });
            commands.methods->method("Set Image Bytes", showBytes, {"Bytes"}).describe("Decodes PNG, JPEG or SVG bytes. An invalid image keeps the previous picture.");
            commands.add("Clear Image", {}, +[](FormImage& view) { view.clearImage(); });
            commands.read("Has Image", {}, +[](const FormImage& view) { return !view.imageSize().empty(); });
            commands.read("Get Image Width", {}, +[](const FormImage& view) { return std::int64_t(view.imageSize().width); });
            commands.read("Get Image Height", {}, +[](const FormImage& view) { return std::int64_t(view.imageSize().height); });
        },
        .properties = {{"fit", "Image fit", 0, {"Fit", "Cover", "Stretch", "Original size"}},
                       {"imageX", "Image horizontal alignment", 1, {"Start", "Center", "End"}, 0, 0, true},
                       {"imageY", "Image vertical alignment", 1, {"Top", "Center", "Bottom"}, 0, 0, true},
                       {"tooltip", "Tooltip", ""}},
        .targetType = "FormImage", .targetLabel = "Image View", .target = makeTarget<ImageTarget>};
}

ControlType spacerType() {
    return {.type = "Spacer",
        .create = [](const FormItem&, FormEvent fire) { return std::make_unique<Spacer>(!fire); },
        .targetLabel = "Spacer"};
}

ControlType separatorType() {
    return {.type = "Separator",
        .create = [](const FormItem& item, FormEvent) { return std::make_unique<Separator>(item); },
        .properties = {{"orientation", "Orientation", 0, {"Automatic", "Horizontal", "Vertical"}},
                       {"thickness", "Thickness", 1.0, {}, 1, 16, false, 1}},
        .targetLabel = "Separator"};
}

} // namespace flowgui::controls
