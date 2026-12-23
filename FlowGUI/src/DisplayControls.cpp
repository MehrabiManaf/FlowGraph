// SPDX-License-Identifier: GPL-3.0-only
#include "ControlSupport.hpp"
#include "FormLayoutView.hpp"
#include <GLWidgets/Widgets/StatusBar.hpp>
#include <mutex>
#include <FlowGraph/Encoding.hpp>
#include <FlowGraph/SharedTypes/Image.hpp>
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
            setImage(bytes);
    }
    void display(std::shared_ptr<fg::Image> image) {
        if (!image) {
            image_.reset();
            clear();
            return;
        }
        if (image_ && image_->width() == image->width() && image_->height() == image->height() &&
            image_->format() == image->format() && image_->alphaMode() == image->alphaMode()) {
            const auto& old = image_->planes().front();
            const auto& next = image->planes().front();
            if (old.storage.data() == next.storage.data() && old.offset == next.offset && old.stride == next.stride) return;
        }
        const auto pixels = image->pixels(fg::PixelFormat::RGBA8, fg::AlphaMode::Premultiplied);
        if (setPixels({image->width(), image->height()}, {pixels.data(), pixels.size()}))
            image_ = std::move(image);
    }
    std::shared_ptr<fg::Image> image() const {
        // Embedded resources already have a raster. Materialize a shared
        // snapshot only if the graph asks for it (SVG may be supersampled).
        if (!image_ && !imageSize().empty()) {
            const auto size = imageSize();
            image_ = fg::Image::create(size.width, size.height, fg::PixelFormat::RGBA8,
                                       {sourcePixels()}, fg::AlphaMode::Premultiplied);
        }
        return image_ ? image_->snapshot() : nullptr;
    }

private:
    fg::Bytes sourcePixels() const {
        const auto src = picture().rasterSize(), dst = imageSize();
        const auto data = picture().pixels();
        if (src.width == dst.width && src.height == dst.height)
            return fg::Bytes(data.data(), data.size_bytes());

        // Only small SVGs are supersampled. Average in premultiplied space
        // to preserve translucent edges at the original logical resolution.
        std::string pixels(std::size_t(dst.width) * dst.height * 4, '\0');
        auto* out = pixels.data();
        for (int y = 0; y < dst.height; ++y) {
            const int top = y * src.height / dst.height, bottom = (y + 1) * src.height / dst.height;
            for (int x = 0; x < dst.width; ++x) {
                const int left = x * src.width / dst.width, right = (x + 1) * src.width / dst.width;
                const int count = (bottom - top) * (right - left);
                int sum[4]{};
                for (int j = top; j < bottom; ++j)
                    for (int i = left; i < right; ++i) {
                        const auto pixel = data[j * src.width + i];
                        for (int c = 0; c < 4; ++c) sum[c] += (pixel >> (8 * c)) & 255;
                    }
                for (int channel : sum) *out++ = char((channel + count / 2) / count);
            }
        }
        return fg::Bytes(std::move(pixels));
    }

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
    mutable std::shared_ptr<fg::Image> image_;
    bool designer_;
};

struct ImageTarget final : ControlReference {
    using ControlReference::ControlReference;
    void setImage(std::shared_ptr<fg::Image> image) {
        if (!image) throw fg::ScriptError("Set Image needs an image.");
        const auto w = image->width(), h = image->height();
        if (w > 8192 || h > 8192 || w * h > 32 * 1024 * 1024)
            throw fg::ScriptError("Image View supports up to 8192 pixels per side and 33554432 pixels total.");
        submit(image->snapshot());
    }
    void clearImage() { submit({}); }

    // A read ends the current batch. A later event cannot replace the image
    // that this read is about to observe, even if the UI hasn't run yet.
    template<class Result>
    auto read(Result (*query)(const FormImage&)) const {
        pending_.reset();
        return Commands<FormImage, ImageTarget>::invokeOnUi<Result>(*this, query);
    }
private:
    struct Pending {
        std::mutex mutex;
        std::shared_ptr<fg::Image> image; // null means Clear Image
        bool posted = false;
    };
    mutable std::shared_ptr<Pending> pending_;

    void submit(std::shared_ptr<fg::Image> image) {
        if (!pending_) pending_ = std::make_shared<Pending>();
        {
            std::lock_guard lock(pending_->mutex);
            pending_->image.swap(image);
            if (pending_->posted) return;
            pending_->posted = true;
        }
        update<FormImage>([slot = pending_](FormImage& view) {
            std::shared_ptr<fg::Image> next;
            {
                std::lock_guard lock(slot->mutex);
                next = std::move(slot->image);
                slot->posted = false;
            }
            view.display(std::move(next));
        });
    }
};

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
            Commands<FormImage, ImageTarget> commands{reg, id, widget, dispatch, "FormImage"};
            commands.methods->method("Set Image", &ImageTarget::setImage, {"Image"})
                .describe("Queue a decoded image without waiting for display. Only the newest pending image is shown.");
            commands.methods->method("Clear Image", &ImageTarget::clearImage);
            commands.methods->method("Get Image", [](const ImageTarget& target) {
                return target.read(+[](const FormImage& view) { return view.image(); });
            });
            commands.methods->method("Has Image", [](const ImageTarget& target) {
                return target.read(+[](const FormImage& view) { return !view.imageSize().empty(); });
            });
            commands.add("Set Fit", {"Fit"}, +[](FormImage& view, std::int64_t fit) {
                if (fit >= 0 && fit <= 3) view.setFit(static_cast<glw::ImageView::Fit>(fit));
            });
            commands.add("Set Alignment", {"Horizontal", "Vertical"}, +[](FormImage& view, double x, double y) {
                view.setPosition(float(x), float(y));
            });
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
