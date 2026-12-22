// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Form.hpp"
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Text/Font.hpp>
#include <GLWidgets/Text/TextLayout.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <algorithm>
#include <cmath>

namespace flowgui {

// A design-time frame. Only the trailing edges move in a managed layout.
// Dragging a grip previews the change in place and commits once on release.
class SlotFrame final : public glw::Widget {
public:
    using Resize = std::function<void(glw::Size, bool)>;
    SlotFrame(std::unique_ptr<glw::Widget> view, const Placement& slot, LayoutKind parent,
              std::function<void()> select, glw::DragData drag, Resize resize)
        : width_(slot.widthLimits), height_(slot.heightLimits), parentKind_(parent),
          select_(std::move(select)), drag_(std::move(drag)), resize_(std::move(resize)) {
        setAlignment(view->horizontalAlignment(), view->verticalAlignment());
        setSizePolicy(view->horizontalSizePolicy(), view->verticalSizePolicy());
        setStretch(view->stretch());
        setMinimumSize(view->minimumSize());
        setMaximumSize(view->maximumSize());
        setMargin(view->margin());
        view->setMargin({});
        setClipsChildren(true);
        // Preview controls should never take focus or replace a grip's cursor.
        // Containers, tab bars and editable menus still handle their own input.
        if (select_) makePassive(*view);
        add(std::move(view));
    }

    // Recreate just the preview. The slot retains its layout constraints,
    // selection, and position in the hierarchy.
    void replacePreview(std::unique_ptr<glw::Widget> view) {
        view->setMargin({});
        makePassive(*view);
        auto* previous = children().front().get();
        add(std::move(view));
        removeChild(*previous);
        invalidateLayout();
        invalidatePaint();
    }

    void setSelected(bool selected) {
        selected_ = selected;
        invalidatePaint();
    }

    glw::Size leastSize() const override {
        const auto child = children().front()->leastSize();
        return {std::max(minimumSize().width, std::min(maximumSize().width, child.width)),
                std::max(minimumSize().height, std::min(maximumSize().height, child.height))};
    }

private:
    struct Grip { bool width, height; };
    struct Drag {
        Grip grip;
        glw::Point origin;
        glw::Size initial, minimum, maximum;
        glw::SizePolicy horizontal, vertical;
        float scaleX, scaleY;
        glw::Size changed{};
    };

    static void makePassive(glw::Widget& view) {
        view.setFocusable(false);
        view.setHitTestVisible(false);
        for (const auto& child : view.children()) makePassive(*child);
    }

    void arrangeContent(const glw::Rect& area) override { children().front()->arrange(area); }

    float scale(bool across) const {
        const bool along = parentKind_ == (across ? LayoutKind::Horizontal : LayoutKind::Vertical);
        const auto alignment = across ? horizontalAlignment() : verticalAlignment();
        float direction = across && rightToLeft() ? -1.0f : 1.0f;
        if (!along && alignment == glw::Alignment::End) direction *= -1;
        if (!along && alignment == glw::Alignment::Center) direction *= 2;
        return direction;
    }

    Grip gripAt(glw::Point point) const {
        if (!selected_) return {};
        const float dx = scale(true) > 0 ? size().width - point.x : point.x;
        const float dy = scale(false) > 0 ? size().height - point.y : point.y;
        if (dx <= 10 && dy <= 10) return {true, true};
        return {dx <= 6, dy <= 6};
    }

    std::optional<glw::platform::Cursor> cursorAt(glw::Point point) const override {
        using Cursor = glw::platform::Cursor;
        const auto g = resizing_ ? resizing_->grip : gripAt(point);
        if (g.width && g.height) return scale(true) * scale(false) > 0 ? Cursor::ResizeDiagonal : Cursor::ResizeAntiDiagonal;
        if (g.width) return Cursor::ResizeHorizontal;
        if (g.height) return Cursor::ResizeVertical;
        if (select_) return Cursor::Move;
        return {};
    }

    void onPreviewMouse(glw::MouseEvent& event) override {
        // Captured events go straight to onMouse. Getting another routed
        // event during a drag means the window lost capture.
        if (resizing_) cancel();
        if (event.type != glw::MouseEventType::Press || event.button != glw::platform::MouseButton::Left) return;
        const auto grip = gripAt(event.position);
        if (grip.width || grip.height) {
            event.handled = true;
            setFocusable(true);
            focus();
            resizing_ = Drag{grip, mapToRoot(event.position), size(), minimumSize(), maximumSize(),
                             horizontalSizePolicy(), verticalSizePolicy(), scale(true), scale(false)};
        } else if (select_) {
            event.handled = true;
            press_ = event.position;
            select_();
        }
    }

    void onMouse(glw::MouseEvent& event) override {
        if (resizing_) {
            event.handled = true;
            if (event.type == glw::MouseEventType::Move) {
                auto& drag = *resizing_;
                const auto delta = mapToRoot(event.position) - drag.origin;
                const auto dimension = [](float initial, float distance, float factor, const SlotLimits& limits) {
                    if (std::abs(distance) < 2) return 0.0f;
                    const float value = limits.clamp(std::round(initial + factor * distance));
                    return std::abs(initial - value) < 0.5f ? 0.0f : value;
                };
                const glw::Size next{
                    drag.grip.width ? dimension(drag.initial.width, delta.x, drag.scaleX, width_) : 0,
                    drag.grip.height ? dimension(drag.initial.height, delta.y, drag.scaleY, height_) : 0};
                if (next == drag.changed) return;
                if ((drag.changed.width && !next.width) || (drag.changed.height && !next.height))
                    restore(drag);
                drag.changed = next;
                if (next.width) setFixedWidth(next.width);
                if (next.height) setFixedHeight(next.height);
                resize_(next, false);
            } else if (event.type == glw::MouseEventType::Release && event.button == glw::platform::MouseButton::Left) {
                const auto changed = resizing_->changed;
                resizing_.reset();
                invalidatePaint();
                if (changed != glw::Size{}) resize_(changed, true);
            }
            return;
        }
        if (event.type == glw::MouseEventType::Release) press_.reset();
        if (event.type == glw::MouseEventType::Move && press_ && root() &&
            std::hypot(event.position.x - press_->x, event.position.y - press_->y) > 5.0f) {
            press_.reset();
            event.handled = root()->startDrag({.data = drag_});
        }
    }

    void restore(const Drag& state) {
        setSizePolicy(state.horizontal, state.vertical);
        setMinimumSize(state.minimum);
        setMaximumSize(state.maximum);
        invalidatePaint();
    }

    void cancel() {
        restore(*resizing_);
        resizing_.reset();
        resize_({}, false);
    }

    void onKey(glw::KeyEvent& event) override {
        if (resizing_ && event.pressed && event.key == glw::platform::Key::Escape) {
            event.handled = true;
            cancel();
        }
    }

    void onFocusChanged(bool focused) override {
        if (!focused && resizing_) cancel();
    }

    void paintOver(glw::PaintContext& context) override {
        if (!selected_) return;
        const auto& palette = context.ui.theme.palette;
        auto& p = context.painter;
        const glw::Rect area{0, 0, size().width, size().height};
        p.strokeRoundedRect(area.inflated(-1), 3, 1.5f, palette.accent);
        const float x = scale(true) > 0 ? area.width - 4 : 4;
        const float y = scale(false) > 0 ? area.height - 4 : 4;
        const auto mark = [&](glw::Rect rect) {
            p.fillRoundedRect(rect, 2, palette.accent);
            p.strokeRoundedRect(rect, 2, 1, palette.onAccent);
        };
        if (area.height >= 26) mark({x - 2.5f, area.height / 2 - 6, 5, 12});
        if (area.width >= 26) mark({area.width / 2 - 6, y - 2.5f, 12, 5});
        mark({x - 3.5f, y - 3.5f, 7, 7});
        if (!resizing_ || resizing_->changed == glw::Size{}) return;
        const auto value = std::to_string(std::lround(area.width)) + " \xC3\x97 " + std::to_string(std::lround(area.height));
        const glw::text::TextLayout text(value, {{&context.ui.fonts.defaultFont()}, 12});
        const auto label = text.size();
        if (label.width + 10 > area.width || label.height + 4 > area.height) return;
        const auto origin = area.center() - glw::Point{label.width / 2, label.height / 2};
        p.fillRoundedRect({origin.x - 5, origin.y - 2, label.width + 10, label.height + 4}, 4, palette.accent);
        context.drawText(text, origin, palette.onAccent);
    }

    SlotLimits width_, height_;
    LayoutKind parentKind_;
    std::function<void()> select_;
    glw::DragData drag_;
    Resize resize_;
    bool selected_ = false;
    std::optional<glw::Point> press_;
    std::optional<Drag> resizing_;
};
}
