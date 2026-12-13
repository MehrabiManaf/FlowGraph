// SPDX-License-Identifier: GPL-3.0-only
#include "TutorialDemo.hpp"

#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Text/Font.hpp>
#include <GLWidgets/Text/TextLayout.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <algorithm>
#include <chrono>
#include <optional>
#include <utility>

namespace flowstudio {
namespace {
using Demo = Tutorials::Demo;
using glw::Point;
using glw::Rect;
using glw::Color;

float phase(float t, float start, float end) {
    return std::clamp((t - start) / (end - start), 0.f, 1.f);
}

void drawPointer(glw::paint::Painter& p, Point tip, float pulse, Color accent) {
    if (pulse > 0 && pulse < 1)
        p.strokeCircle(tip, 4 + 12 * pulse, 2, glw::withAlpha(accent, 1 - pulse));
    const Point shape[]{tip, tip + Point{1, 16}, tip + Point{5, 12}, tip + Point{8, 18},
                        tip + Point{11, 16.5f}, tip + Point{8, 11}, tip + Point{14, 11}};
    const Point head[]{shape[0], shape[1], shape[6]};
    const Point tail[]{shape[2] - Point{1, 2}, shape[3], shape[4], shape[5] - Point{1, 2}};
    p.fillConvexPolygon(head, {1, 1, 1, 1});
    p.fillConvexPolygon(tail, {1, 1, 1, 1});
    p.drawPolygon(shape, 1.3f, {.08f, .11f, .16f, 1});
}
}

TutorialDemo::TutorialDemo(Demo demo) : demo_(std::move(demo)) {
    setMinimumSize({0, 86});
    setMaximumSize({glw::unbounded, 86});
    setHitTestVisible(false);
}

void TutorialDemo::onRootChanged() {
    if (root()) replay();
    else progress_.set(1);
}

void TutorialDemo::replay() {
    progress_.set(0);
    const int duration = demo_.kind == Demo::Panels ? 3200 : 1900;
    progress_.animateTo(context() ? context()->scheduler : nullptr, 1, std::chrono::milliseconds(duration), glw::Easing::Linear);
}

void TutorialDemo::paint(glw::PaintContext& context) {
    auto& p = context.painter;
    const auto& c = context.ui.theme.palette;
    const auto& translator = context.ui.translator;
    const auto& font = context.ui.fonts.defaultFont();
    const float width = size().width;
    if (width < 120) return;
    const float t = progress_.value();
    const float travel = glw::ease(glw::Easing::InOutCubic, phase(t, .19f, .79f));
    const auto tint = glw::mix(c.base, c.accent, .15f);
    const auto source = translator.resolve(demo_.source), target = translator.resolve(demo_.target);
    const auto left = translator.resolve(demo_.sourceDetail), right = translator.resolve(demo_.targetDetail);
    const auto text = [&](Rect box, const std::string& value, Color ink, std::optional<float> reveal = {}) {
        if (value.empty() || box.width <= 0) return;
        glw::text::TextLayout layout(value, {{&font}, 13.f});
        if (layout.size().width > box.width)
            layout = glw::text::TextLayout(value, {{&font}, std::max(9.f, 13 * box.width / layout.size().width)});
        const auto [w, h] = layout.size();
        const float x = box.x + (box.width - w) / 2;
        const float y = box.y + (box.height - h) / 2 + layout.opticalOffset();
        p.pushClip(box);
        if (reveal) {
            // Reveal whole characters. A caret after the last space makes a
            // trailing blank in a Concat prefix visible even after playback.
            const float end = layout.caret(value.size()).top.x;
            const auto offset = layout.hitTest({end * *reveal, h / 2});
            const float caret = x + (*reveal == 1 ? end : layout.caret(offset).top.x);
            p.pushClip({box.x, box.y, std::max(0.f, caret - box.x), box.height});
            context.drawText(layout, {x, y}, ink);
            p.popClip();
            p.drawLine({caret + 1, y}, {caret + 1, y + h}, 1.3f, c.accent);
        } else context.drawText(layout, {x, y}, ink);
        p.popClip();
    };
    const auto box = [&](Rect r, bool active) {
        p.fillRoundedRect(r, 5, active ? tint : c.surface);
        p.strokeRoundedRect(r, 5, 1, active ? c.accent : c.outline);
    };
    const auto arrow = [&](float x1, float x2, float y) {
        p.drawLine({x1, y}, {x2, y}, 1.6f, c.accent);
        const float tail = x2 + (x2 > x1 ? -5.f : 5.f);
        const Point head[]{{tail, y - 4}, {x2, y}, {tail, y + 4}};
        p.drawPolyline(head, 1.6f, c.accent);
    };
    p.fillRoundedRect({0, 0, width, 86}, 7, c.base);
    const float w = (width - 78) / 2;
    switch (demo_.kind) {
    case Demo::Panels: {
        const bool rtl = rightToLeft();
        const float start = rtl ? width - w - 9 : 9;
        const float end = width - start - w;
        const float slide = glw::ease(glw::Easing::InOutCubic, phase(t, .43f, .91f));
        const float x = start + (end - start) * slide;
        const float handle = start + (rtl ? w - 19 : 19);
        const float tab = phase(t, .20f, .32f);
        p.strokeRoundedRect({start, 12, w, 62}, 5, 1, c.outline);
        p.strokeRoundedRect({end, 12, w, 62}, 5, 1, c.accent);
        arrow(start + (rtl ? -9 : w + 9), end + (rtl ? w + 9 : -9), 43);
        if (t >= .43f) {
            const Rect guide{end + w / 2 - 11, 32, 22, 22};
            box(guide, true);
            p.fillRoundedRect(guide.inflated(-5), 2, c.accent);
        }
        const float y = 12 - 28 * slide * (1 - slide);
        box({x, y, w, 62}, true);
        if (tab < 1) {
            p.fillRoundedRect({handle - 12, y, 24, 10}, 3, c.accent);
            const Point chevron[]{{handle - 3, y + 3}, {handle, y + 6}, {handle + 3, y + 3}};
            p.drawPolyline(chevron, 1.5f, c.onAccent);
        }
        if (tab > 0) {
            const Rect bar{x + 2, y + 1, w - 4, 23 * tab};
            p.fillRoundedRect(bar, 4, c.accent);
            if (tab == 1) text(bar, source, c.onAccent);
        }
        const auto line = glw::withAlpha(c.mutedText, .48f);
        p.fillRoundedRect({x + 10, y + 35, w * .72f, 3}, 1, line);
        p.fillRoundedRect({x + 10, y + 47, w * .5f, 3}, 1, line);
        const float grab = phase(t, .25f, .40f);
        drawPointer(p, {handle + (x - start) + (start + w / 2 - handle) * grab, y + 6 + 12 * grab},
                    t < .5f ? phase(t, .12f, .32f) : phase(t, .88f, 1), c.accent);
        break;
    }
    case Demo::Drag: {
        text({8, 5, w, 24}, left, c.mutedText);
        text({width - w - 8, 5, w, 24}, target, c.mutedText);
        const Rect origin{8, 32, w, 32}, end{width - w - 8, 32, w, 32};
        box(origin, false);
        text(origin, source, c.text);
        p.strokeRoundedRect(end, 5, 1, c.outline);
        arrow(origin.right() + 9, end.x - 9, 48);
        const Rect moving{origin.x + (end.x - origin.x) * travel, 32 - 42 * travel * (1 - travel), w, 32};
        box(moving, true);
        text(moving, travel > .85f && !right.empty() ? right : source, c.text);
        drawPointer(p, {moving.right() - 15, moving.bottom() - 6}, phase(t, travel < .5f ? .05f : .78f, travel < .5f ? .29f : .99f), c.accent);
        break;
    }
    case Demo::Wire: {
        const bool exec = left.empty() && right.empty();
        const auto node = [&](float x, const std::string& title, const std::string& label, bool output) {
            const Rect body{x, 11, w, 62};
            box(body, false);
            const Rect header{x + 1, 12, w - 2, 26};
            p.fillRoundedRect(header, 4, tint);
            text(header.inflated(-2), title, c.text);
            text({x + 13, 39, w - 26, 32}, label, c.text);
            const Point pin{output ? body.right() - 9 : x + 9, 55};
            if (exec) {
                const Point triangle[]{pin + Point{-4, -6}, pin + Point{5, 0}, pin + Point{-4, 6}};
                p.fillConvexPolygon(triangle, c.text);
            } else p.fillCircle(pin, 4.5f, c.accent);
            return pin;
        };
        const auto a = node(8, source, left, true);
        const auto b = node(width - w - 8, target, right, false);
        const Point tip{a.x + (b.x - a.x) * travel, a.y - 36 * travel * (1 - travel)};
        if (travel > 0) p.drawBezier(a, a + Point{26 * travel, 0}, tip - Point{26 * travel, 0}, tip, 2, exec ? c.text : c.accent);
        drawPointer(p, tip + Point{0, 2}, phase(t, .78f, 1), c.accent);
        break;
    }
    case Demo::Edit:
    case Demo::Add:
    case Demo::Search: {
        const bool add = demo_.kind == Demo::Add;
        const bool search = demo_.kind == Demo::Search;
        const float y = left.empty() ? 26.f : 8.f;
        const Rect field{w + 22, y, width - w - 34, 32};
        text({7, y, w - (add ? 20.f : 0.f), 32}, source, c.text);
        if (add) {
            const Point plus{w - 2, y + 16};
            p.drawLine(plus - Point{6, 0}, plus + Point{6, 0}, 2, c.accent);
            p.drawLine(plus - Point{0, 6}, plus + Point{0, 6}, 2, c.accent);
        }
        if (search) arrow(w - 2, w + 13, y + 16);
        box(field, t > .13f);
        text(field.inflated(-4), target, c.text, phase(t, .23f, .76f));
        if (!left.empty()) {
            const Rect second{field.x, 46, field.width, 32};
            text({7, 46, w, 32}, left, c.text);
            box(second, t > .75f);
            text(second, right, c.text, phase(t, .68f, .92f));
        }
        const float start = add || search ? w - 3 : field.x + 10;
        drawPointer(p, {start, y + 21}, phase(t, .06f, .36f), c.accent);
        break;
    }
    case Demo::Click:
    case Demo::Key:
    case Demo::Watch: {
        const bool key = demo_.kind == Demo::Key;
        const bool watch = demo_.kind == Demo::Watch;
        const float buttonWidth = key ? 62.f : w;
        const float x = width - buttonWidth - (key ? 36.f : 15.f);
        const float press = phase(t, .42f, .47f) - phase(t, .62f, .7f);
        const Rect button{x, 24 + 3 * press, buttonWidth, 36};
        if (key && target == "F9") {
            const Rect node{17, 20, x - 46, 46};
            box(node, true);
            text(node.inflated(-5), source, c.text);
            if (t > .42f) {
                p.fillCircle({node.x, node.y}, 7, {.88f, .15f, .21f, 1});
                p.fillRoundedRect({node.x - 2.5f, node.y - 2.5f, 5, 5}, 1, {1, 1, 1, 1});
            }
        } else text({10, 14, x - 26, 58}, source, c.text);
        if (key) p.fillRoundedRect({x, 29, buttonWidth, 36}, 6, c.outline);
        box(button, t > .42f);
        text(button.inflated(-3), target, c.text);
        if (watch) p.fillRoundedRect({x, 65, buttonWidth * travel, 3}, 1, c.accent);
        else if (!key) drawPointer(p, {x + buttonWidth - 14, 54 + (1 - phase(t, 0, .42f)) * 11}, phase(t, .42f, .74f), c.accent);
        break;
    }
    case Demo::None: break;
    }
}

}
