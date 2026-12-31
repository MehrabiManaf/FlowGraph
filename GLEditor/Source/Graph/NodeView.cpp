// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: GPL-3.0-only
#include "Graph/NodeView.hpp"
#include <FlowGraph/SharedTypes/Geometry.hpp>

#include "Graph/GraphView.hpp"
#include "NodeTexts.hpp"
#include "Panels/Elide.hpp"

#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Bevel.hpp>
#include <GLWidgets/Text/Font.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <algorithm>
#include <chrono>

namespace fged::gl {

namespace {

// A reroute: a small pill, its input and output near its ends; pressed between them it is taken (moved), on
// them a link is dragged from it.
constexpr float rerouteWidth = 44, rerouteHeight = 20, rerouteInset = 9, rerouteHit = 4.5f;
constexpr glw::Insets titleMargins{10, 6, 10, 6};
constexpr glw::Insets pinMargins{6, 2, 6, 2};
constexpr float pinSpacing = 5, sideSpacing = 14;
constexpr float bottomMargin = 5;                       // under the last row of pins
constexpr glw::Size dataConnector{12, 12}, arrayConnector{arrayConnectorWidth, 12}, execConnector{12, 15};
constexpr float editorMinimum = 22, editorMaximum = 400, editorHeight = 20, checkSize = 14;
constexpr std::size_t valueShown = 200;                 // of a long text, what its box shows

float boxWidth(const glw::text::TextLayout& layout, bool choice) {
    // The layout's size omits trailing spaces, but the value box needs room for them.
    const float end = layout.caret(layout.text().size()).top.x;
    const float textWidth = std::max(layout.size().width, end) - std::min(0.0f, end);
    return std::clamp(textWidth + 12 + (choice ? 14.0f : 0.0f), editorMinimum, editorMaximum);
}

std::string valuePreview(const std::string& value) {
    std::size_t end = std::min(value.size(), valueShown);
    if (end < value.size()) {
        while (end > 0 && (static_cast<unsigned char>(value[end]) & 0xC0) == 0x80)
            --end;
    }
    std::string shown = value.substr(0, end);
    if (end < value.size())
        shown += "\u2026";
    std::replace(shown.begin(), shown.end(), '\n', ' ');
    return shown;
}

// A value as a tooltip shows it: of a long one (a text of a megabyte), its first lines and characters, then "...".
std::string tipValue(const std::string& value) {
    constexpr std::size_t most = 600, lines = 12;
    std::size_t end = 0, line = 0;
    while (end < value.size() && end < most && line < lines) {
        if (value[end] == '\n')
            ++line;
        ++end;
    }
    if (end >= value.size())
        return value;
    while (end > 0 && (static_cast<unsigned char>(value[end]) & 0xC0) == 0x80)
        --end;
    return value.substr(0, end) + "\u2026";
}

// "In" and "Then" are what every execution pin is: their names are not shown.
bool hiddenLabel(const fg::CompiledPin& p) {
    return p.kind == fg::PinKind::Exec && (p.name == "In" || p.name == "Then");
}

std::string typeName(const fg::TypeDesc* t) {
    if (!t)
        return {};
    switch (t->kind) {
    case fg::TypeKind::Array: return "array<" + typeName(t->elem) + ">";
    case fg::TypeKind::Map: return "map<" + typeName(t->keyType) + ", " + typeName(t->elem) + ">";
    default: return t->name;
    }
}

} // namespace

NodeView::NodeView(GraphView& graph, fg::NodeId id) : graph_(graph), id_(id) {}

void NodeView::setNode(const fg::CompiledNode& node, const fg::Node& source, bool error, bool warning, std::string diagnostics) {
    node_ = node;
    // Keep explicit literals visible even after reopening the graph.
    for (auto& pin : node_.pins)
        if (pin.advanced && pin.dir == fg::PinDir::In &&
            (source.defaults.contains(pin.name) || (pin.byRef && !pin.isConst)))
            pin.advanced = false;
    if (node.defId == "system.run") {
        const int i = node.findPinIndex("Timeout", fg::PinDir::In);
        if (i >= 0 && (node.pins[i].connected || node.pins[i].def.toFloat() > 0))
            for (auto& pin : node_.pins)
                if (pin.name == "Timed Out") pin.advanced = false;
    }
    error_ = error;
    warning_ = warning;
    diagnostics_ = std::move(diagnostics);
    reroute_ = node.op == fg::NodeOp::Reroute;
    title_ = nodeTitle(node);
    header_ = node.def ? headerColor(node.def->style) : rgb(120, 40, 120);
    laidOut_ = false;
    invalidateLayout();
    invalidatePaint();
}

namespace {
constexpr auto flashTime = std::chrono::milliseconds(600);
} // namespace

void NodeView::flash() {
    flashed_ = graph_.now();
    invalidatePaint();
}

bool NodeView::flashing() const {
    return flashed_ && graph_.now() - *flashed_ < flashTime;
}

void NodeView::setSelected(bool selected) {
    if (selected == selected_)
        return;
    selected_ = selected;
    invalidatePaint();
}

void NodeView::onStyleChanged() {
    laidOut_ = false;
    invalidateLayout();
}

glw::Size NodeView::measureContent(glw::Size) {
    if (!laidOut_)
        layout();
    return {width_, height_};
}

void NodeView::layout() {
    const glw::UiContext* ui = context();
    if (!ui)
        return;
    laidOut_ = true;
    const GraphColors colors = GraphColors::of(ui->theme);
    const fg::Registry& reg = graph_.registry();
    const glw::text::TextStyle textStyle{{&ui->fonts.defaultFont()}, ui->theme.fontSize};
    inputs_.clear();
    outputs_.clear();

    const auto make = [&](const fg::CompiledPin& p) {
        Pin v;
        v.name = p.name;
        v.label = hiddenLabel(p) ? std::string() : pinLabel(node_, p.name);
        v.kind = p.kind;
        v.dir = p.dir;
        v.color = pinColor(reg, p, colors);
        v.keyColor = p.type && p.type->kind == fg::TypeKind::Map && !p.wildcard && p.type->keyType ? colors.typed(rgb(reg.typeColor(p.type->keyType))) : v.color;
        v.connected = p.connected;
        v.byRef = p.byRef;
        v.isConst = p.isConst;
        v.wildcard = p.wildcard;
        v.container = !p.type ? 0 : p.type->kind == fg::TypeKind::Array ? 1 : p.type->kind == fg::TypeKind::Map ? 2 : 0;
        v.typeName = p.kind == fg::PinKind::Exec ? std::string() : typeName(p.type);
        if (p.isConst) v.typeName = "const " + v.typeName;
        if (p.byRef) v.typeName += "&";
        v.type = p.type;
        v.def = p.def;
        v.doc = pinDoc(node_.defId, p.name, p.doc);
        if (p.kind == fg::PinKind::Data && p.dir == fg::PinDir::In && !p.connected && !p.byRef && p.type) {
            switch (p.type->kind) {
            case fg::TypeKind::Class:
                if (fg::hasGeometryLiteral(p.type)) v.editor = Editor::Line;
                break;
            case fg::TypeKind::Bool: v.editor = Editor::Check; break;
            case fg::TypeKind::Int:
            case fg::TypeKind::Float:
            case fg::TypeKind::String:
            case fg::TypeKind::Byte:
            case fg::TypeKind::Bytes: v.editor = Editor::Line; break;
            case fg::TypeKind::Enum: v.editor = Editor::Choice; break;
            default: break;
            }
            v.value = v.editor == Editor::Check ? (p.def.toBool() ? "x" : "") : defaultText(p);
            if (p.type->kind == fg::TypeKind::String) {
                if (const auto* choices = graph_.literalChoices(node_.defId, p.name)) {
                    v.editor = Editor::Choice;
                    for (const auto& [key, label] : *choices)
                        if (v.value == key) { v.value = label; break; }
                }
            }
        }
        if (!v.label.empty())
            v.labelText.emplace(v.label, textStyle);
        if (v.editor == Editor::Line || v.editor == Editor::Choice) {
            const std::string& value = previewText_ && previewPin_ == v.name ? *previewText_ : v.value;
            v.valueText.emplace(valuePreview(value), textStyle);
        }
        return v;
    };
    operandText_.reset();
    operandRect_ = {};
    if (node_.def) {
        for (const auto& setting : node_.def->settings) {
            if (setting.key != "operands" || setting.kind != fg::NodeSetting::Kind::Count) continue;
            operands_ = 0;
            for (int i : node_.dataIn) {
                const auto& name = node_.pins[i].name;
                if (name.size() == 1 && name[0] == 'A' + operands_) ++operands_;
            }
            maximumOperands_ = setting.max;
            if (operands_ < maximumOperands_) operandText_.emplace(translate(glw::tr("Add Input")), textStyle);
        }
    }
    advancedText_.reset();
    advancedRect_ = {};
    bool hasAdvanced = false;
    const auto append = [&](const auto& indices, std::vector<Pin>& pins) {
        for (int i : indices) {
            const auto& pin = node_.pins[std::size_t(i)];
            if (pin.hidden) continue;
            if (pin.advanced && !pin.connected) {
                hasAdvanced = true;
                if (!advancedOpen_) continue;
            }
            pins.push_back(make(pin));
        }
    };
    append(node_.execIn, inputs_);
    append(node_.dataIn, inputs_);
    append(node_.execOut, outputs_);
    append(node_.dataOut, outputs_);

    if (reroute_) {
        layoutReroute();
        return;
    }

    titleText_.emplace(title_, glw::text::TextStyle{{&ui->fonts.defaultFont()}, ui->theme.fontSize + 1});
    const glw::Size titleSize = titleText_->size();
    titleRect_ = {0, 0, titleMargins.start + titleSize.width + titleMargins.end, titleMargins.top + titleSize.height + titleMargins.bottom};
    const float textHeight = glw::text::TextLayout("Ag", textStyle).size().height;
    const float pinHeight = std::max({textHeight, editorHeight, execConnector.height}) + pinMargins.top + pinMargins.bottom;

    const auto connectorSize = [](const Pin& v) {
        return v.kind == fg::PinKind::Exec ? execConnector : v.container == 1 ? arrayConnector : dataConnector;
    };
    const auto labelSize = [](const Pin& v) { return v.labelText ? v.labelText->size() : glw::Size{}; };

    // the inputs from the start; how wide they are
    float top = titleRect_.bottom(), inputsWidth = 0;
    for (Pin& v : inputs_) {
        const glw::Size cs = connectorSize(v), ls = labelSize(v);
        v.connector = {pinMargins.start, top + (pinHeight - cs.height) / 2, cs.width, cs.height};
        float x = v.connector.right() + (v.label.empty() ? 0 : pinSpacing);
        if (v.isConst) {
            v.lockRect = {v.connector.right() + 3, top + (pinHeight - 11) / 2, 8, 11};
            x = v.lockRect.right() + pinSpacing;
        }
        v.labelRect = {x, top + (pinHeight - ls.height) / 2, ls.width, ls.height};
        float right = v.labelRect.right();
        if (v.editor != Editor::None) {
            const float w = v.editor == Editor::Check ? checkSize
                                                     : boxWidth(*v.valueText, v.editor == Editor::Choice);
            const float h = v.editor == Editor::Check ? checkSize : editorHeight;
            v.editorRect = {right + pinSpacing, top + (pinHeight - h) / 2, w, h};
            right = v.editorRect.right();
            // Keep the picker for older plugins with a string pin named Color.
            if (v.editor == Editor::Line && (v.type->name == "Font" || v.type->name == "Color" || v.type->name == "Brush" || v.type->name == "Pen" ||
                (v.name == "Color" && v.type->kind == fg::TypeKind::String))) {
                v.swatchRect = {right + 4, v.editorRect.y, h, h};
                right = v.swatchRect.right();
            }
        }
        inputsWidth = std::max(inputsWidth, right + pinMargins.end);
        top += pinHeight;
    }
    const float inputsBottom = top;
    // the outputs from the end: placed from 0 leftwards, then moved to the end
    top = titleRect_.bottom();
    float outputsWidth = 0;
    for (Pin& v : outputs_) {
        const glw::Size cs = connectorSize(v), ls = labelSize(v);
        v.connector = {-(cs.width + pinMargins.end), top + (pinHeight - cs.height) / 2, cs.width, cs.height};
        float x = v.connector.x - (v.label.empty() ? 0 : pinSpacing) - ls.width;
        if (v.isConst) {
            v.lockRect = {v.connector.x - 3 - 8, top + (pinHeight - 11) / 2, 8, 11};
            x = v.lockRect.x - pinSpacing - ls.width;
        }
        v.labelRect = {x, top + (pinHeight - ls.height) / 2, ls.width, ls.height};
        outputsWidth = std::max(outputsWidth, -(v.labelRect.x - pinMargins.start));
        top += pinHeight;
    }
    const float outputsBottom = top;

    width_ = std::max({titleRect_.width, inputsWidth + sideSpacing + outputsWidth, 60.0f});
    if (operandText_) width_ = std::max(width_, operandText_->size().width + 34);
    if (hasAdvanced) {
        advancedText_.emplace(translate(glw::tr("Advanced")), textStyle);
        width_ = std::max(width_, advancedText_->size().width + 34);
    }
    for (Pin& v : outputs_) {
        v.connector.x += width_;
        v.labelRect.x += width_;
        v.lockRect.x += width_;
    }
    titleRect_.width = width_;
    // a little room under the last row (its value's box not on the edge)
    height_ = std::max({inputsBottom, outputsBottom, titleRect_.bottom() + 4}) + bottomMargin;
    if (operandText_) {
        operandRect_ = {0, height_, width_, operandText_->size().height + 8};
        height_ = operandRect_.bottom();
    }
    if (advancedText_) {
        advancedRect_ = {0, height_, width_, advancedText_->size().height + 8};
        height_ = advancedRect_.bottom();
    }
}

void NodeView::layoutReroute() {
    titleRect_ = {};
    width_ = rerouteWidth;
    height_ = rerouteHeight;
    const float cy = rerouteHeight / 2;
    for (Pin& v : inputs_) {
        v.connector = {rerouteInset - dataConnector.width / 2, cy - dataConnector.height / 2, dataConnector.width, dataConnector.height};
        v.label.clear();
        v.labelText.reset();
        v.editor = Editor::None;
    }
    for (Pin& v : outputs_) {
        v.connector = {rerouteWidth - rerouteInset - dataConnector.width / 2, cy - dataConnector.height / 2, dataConnector.width, dataConnector.height};
        v.label.clear();
        v.labelText.reset();
        v.editor = Editor::None;
    }
}

std::vector<const NodeView::Pin*> NodeView::pins() const {
    std::vector<const Pin*> all;
    for (const Pin& v : inputs_)
        all.push_back(&v);
    for (const Pin& v : outputs_)
        all.push_back(&v);
    return all;
}

const NodeView::Pin* NodeView::pinAtPoint(glw::Point point) const {
    for (const Pin* v : pins()) {
        glw::Rect hit = v->connector.united(v->labelRect);
        if (reroute_)
            hit = {v->connector.center().x - rerouteHit, v->connector.center().y - rerouteHit, 2 * rerouteHit, 2 * rerouteHit};
        if (hit.inflated(2).contains(point))
            return v;
    }
    return nullptr;
}

std::optional<glw::Point> NodeView::pinCenter(const std::string& name, fg::PinDir dir) const {
    for (const Pin* v : pins()) {
        if (v->dir == dir && v->name == name)
            return v->connector.center();
    }
    return std::nullopt;
}

std::optional<NodeView::PinHit> NodeView::pinAt(glw::Point point) const {
    if (const Pin* v = pinAtPoint(point))
        return PinHit{v->name, v->dir, v->kind};
    return std::nullopt;
}

std::optional<NodeView::ValueHit> NodeView::valueAt(glw::Point point) const {
    for (const Pin& v : inputs_) {
        const bool swatch = v.swatchRect.width > 0 && v.swatchRect.contains(point);
        if (v.editor == Editor::None || (!swatch && !v.editorRect.inflated(1).contains(point)))
            continue;
        ValueHit hit;
        hit.kind = v.editor == Editor::Check ? ValueHit::Kind::Check : v.editor == Editor::Choice ? ValueHit::Kind::Choice : ValueHit::Kind::Line;
        hit.pin = v.name;
        if (swatch) hit.kind = v.type->name == "Font" ? ValueHit::Kind::Font : ValueHit::Kind::Color;
        hit.rect = swatch ? v.swatchRect : v.editorRect;
        hit.text = v.value;
        hit.type = v.type;
        hit.value = v.def;
        return hit;
    }
    return std::nullopt;
}

void NodeView::setValuePreview(const std::string& pin, std::optional<std::string> text) {
    if (pin == previewPin_ && text == previewText_)
        return;
    previewPin_ = pin;
    previewText_ = std::move(text);
    laidOut_ = false;
    invalidateLayout();
    invalidatePaint();
}

float NodeView::valueBoxWidth(const glw::UiContext& ui, const std::string& text, bool choice) {
    const glw::text::TextLayout layout(valuePreview(text), glw::text::TextStyle{{&ui.fonts.defaultFont()}, ui.theme.fontSize});
    return boxWidth(layout, choice);
}

std::optional<glw::Rect> NodeView::valueRect(const std::string& pin) const {
    for (const Pin& v : inputs_) {
        if (v.name == pin && v.editor != Editor::None)
            return v.editorRect;
    }
    return std::nullopt;
}

glw::Rect NodeView::bodyRect() const {
    return {0, 0, width_, height_};
}

// ---- painting ----

void NodeView::paint(glw::PaintContext& context) {
    glw::paint::Painter& p = context.painter;
    const glw::Theme& theme = context.ui.theme;
    const glw::NodeStyle& style = theme.node;           // the theme's nodes: their body, header, shadow, corners
    // a style's reliefs (bricks: Solid, Plastic, Metal) as high on the screen as at 100% when the graph is zoomed in: in
    // the graph's units they would grow with it, and their sides - seen in perspective away from the middle of the
    // window - would show as much larger, the corners of a node far from it bent
    const float flatten = std::min(1.0f, 1.0f / std::max(graph_.zoom(), 0.1f));
    const auto atZoom = [flatten](glw::Bevel bevel) {
        bevel.relief *= flatten;
        bevel.roundness *= flatten;
        bevel.edge *= flatten;
        return bevel;
    };
    const GraphColors colors = GraphColors::of(theme);
    const glw::Rect body = bodyRect();
    const bool debugHere = graph_.debugNode() == id_;
    // the corners: the style's, as round as the header allows
    const float radius = std::min(style.cornerRadius, reroute_ ? rerouteHeight / 2 : titleRect_.height / 2);

    glw::Color border = colors.border;
    float borderWidth = 1;
    if (hoveredBody_ || hovered_)
        border = colors.highlight;
    if (error_) {
        border = colors.error;
        borderWidth = 2;
    } else if (warning_ && !selected_) {
        border = colors.warning;
    }
    // a run came to it a moment ago: the border lit, fading
    if (flashing()) {
        const float k = 1 - std::chrono::duration<float>(graph_.now() - *flashed_) / std::chrono::duration<float>(flashTime);
        border = {border.r + (colors.highlight.r - border.r) * k, border.g + (colors.highlight.g - border.g) * k,
                  border.b + (colors.highlight.b - border.b) * k, 1};
        borderWidth = 1 + 2 * k;
    }
    if (debugHere) {
        border = colors.debug;
        borderWidth = 3;
    }

    const auto isHovered = [this](const Pin& v) { return hovered_ && hovered_->name == v.name && hovered_->dir == v.dir; };

    // selected: the theme's ring around it
    const auto selectionRing = [&](float r) {
        if (selected_)
            p.strokeRoundedRect(body.inflated(2.5f), r + 2.5f, 2, colors.selection);
    };

    const auto paintBreakpoint = [&] {
        if (!graph_.isBreakpoint(id_))
            return;
        // Anchor the badge across the top-left corner, clear of the title and pin rows.
        const glw::Point center{1, 0};
        p.fillCircle(center, 8, rgb(61, 24, 30));
        p.fillCircle(center, 6.5f, colors.breakpoint);
        p.fillRoundedRect({center.x - 2.5f, center.y - 2.5f, 5, 5}, 1, rgb(255, 249, 246));
    };

    const auto paintLock = [&](glw::Rect l) {
        const glw::Point shackle[] = {{l.x + 1.5f, l.y + 5},
                                      {l.x + 1.5f, l.y + 2.5f},
                                      {l.x + 4, l.y + 0.5f},
                                      {l.right() - 1.5f, l.y + 2.5f},
                                      {l.right() - 1.5f, l.y + 5}};
        p.drawPolyline(shackle, 1.4f, colors.lock);
        p.fillRoundedRect({l.x, l.y + 4.5f, l.width, 6}, 1.5f, colors.lock);
    };
    const auto paintData = [&](const Pin& v, bool lit) {
        drawPinGlyph(p, v.connector.center(),
                     {.container = v.container, .byRef = v.byRef, .connected = v.connected,
                      .color = lit ? colors.highlight : v.color,
                      .keyColor = lit ? colors.highlight : v.keyColor, .hollow = colors.body});
    };
    if (reroute_) {
        if (style.shadow.a > 0)
            p.drawShadow({body.x, body.y + 2, body.width, body.height}, rerouteHeight / 2, 8, style.shadow);
        glw::paintRaised(p, body, rerouteHeight / 2, colors.body, {0, 0, 0, 0}, atZoom(style.bodyBevel));
        p.strokeRoundedRect(body, rerouteHeight / 2, borderWidth, border);
        selectionRing(rerouteHeight / 2);
        for (const Pin* v : pins()) paintData(*v, isHovered(*v));
        if (!outputs_.empty() && outputs_.front().isConst)
            paintLock({width_ / 2 - 4, height_ / 2 - 5, 8, 10});
        paintBreakpoint();
        return;
    }

    // as the theme's nodes are: a shadow under it, its body raised as the style raises it, its header (in its kind's color)
    // its top, rounded with the body (drawn taller and cut at its bottom), the border over them
    if (style.shadow.a > 0)
        p.drawShadow({body.x, body.y + 3, body.width, body.height}, radius, 12, style.shadow);
    glw::paintRaised(p, body, radius, colors.body, {0, 0, 0, 0}, atZoom(style.bodyBevel));
    p.pushClip(titleRect_);
    glw::paintRaised(p, {0, 0, width_, titleRect_.height + radius}, radius, header_, {0, 0, 0, 0}, atZoom(style.bevel));
    p.popClip();
    p.strokeRoundedRect(body, radius, borderWidth, border);
    selectionRing(radius);
    if (operandText_) {
        const auto& r = operandRect_;
        const float x = (width_ - operandText_->size().width - 15) / 2, y = r.center().y;
        p.drawLine({7, r.y}, {r.right() - 7, r.y}, 1, colors.fieldBorder);
        p.drawLine({x, y}, {x + 8, y}, 1.5f, colors.mutedText);
        p.drawLine({x + 4, y - 4}, {x + 4, y + 4}, 1.5f, colors.mutedText);
        context.drawText(*operandText_, {x + 15, r.y + 4 + operandText_->opticalOffset()}, colors.mutedText);
    }
    if (advancedText_) {
        const auto& r = advancedRect_;
        p.drawLine({7, r.y}, {r.right() - 7, r.y}, 1, colors.fieldBorder);
        if (advancedHover_) p.fillRoundedRect({3, r.y + 1, r.width - 6, r.height - 4}, 4, colors.field);
        const auto ink = advancedHover_ ? colors.highlight : colors.mutedText;
        const float x = (width_ - advancedText_->size().width - 15) / 2;
        const float y = r.center().y, dy = advancedOpen_ ? -2.0f : 2.0f;
        const glw::Point arrow[] = {{x, y - dy}, {x + 4, y + dy}, {x + 8, y - dy}};
        p.drawPolyline(arrow, 1.5f, ink);
        context.drawText(*advancedText_, {x + 15, r.y + 4 + advancedText_->opticalOffset()}, ink);
    }
    if (titleText_)
        context.drawText(*titleText_, {(width_ - titleText_->size().width) / 2, titleMargins.top + titleText_->opticalOffset()}, {1, 1, 1, 1});

    if (node_.defId == "util.print") {
        const auto level = node_.findPinIndex("Level", fg::PinDir::In);
        if (level >= 0 && !node_.pins[level].connected) {
            const auto value = node_.pins[level].def.toInt();
            if (value == 1 || value == 2)
                p.fillCircle({width_ - 9, titleRect_.center().y}, 3.5f, value == 1 ? colors.warning : colors.error);
        }
    }
    paintBreakpoint();
    if (error_ || warning_) {
        const glw::Point at{body.right() + 2, -4};
        p.fillCircle(at, 7, error_ ? colors.error : colors.warning);
        p.drawLine({at.x, at.y - 3.5f}, {at.x, at.y + 1}, 1.6f, {1, 1, 1, 1});
        p.fillCircle({at.x, at.y + 3.2f}, 0.9f, {1, 1, 1, 1});
    }

    for (const Pin* pv : pins()) {
        const Pin& v = *pv;
        const bool lit = isHovered(v);
        const glw::Color c = lit ? colors.highlight : v.color;
        if (v.kind == fg::PinKind::Exec) {
            drawExecGlyph(p, v.connector.center(), c, v.connected, colors.body);
        } else {
            paintData(v, lit);
        }
        if (v.labelText)
            // (the letters centered by themselves, as a field centers what is typed in it: TextLayout::opticalOffset)
            context.drawText(*v.labelText, {v.labelRect.x, v.labelRect.y + v.labelText->opticalOffset()}, lit ? colors.highlight : colors.text);
        if (v.isConst) paintLock(v.lockRect);
        if (v.editor == Editor::Check) {
            // the theme's check box: sunk, or raised in its checked color with its mark
            const glw::CheckBoxStyle& cb = theme.checkBox;
            const glw::Rect r = v.editorRect;
            const float cr = std::min(cb.cornerRadius, r.height / 2);
            if (!v.value.empty()) {
                glw::paintRaised(p, r, cr, cb.checkedBackground.normal, cb.checkedBorder, atZoom(cb.checkedBevel));
                const glw::Point mark[] = {{r.x + 3, r.y + r.height / 2}, {r.x + r.width / 2 - 1, r.bottom() - 3.5f}, {r.right() - 3, r.y + 3.5f}};
                p.drawPolyline(mark, 1.6f, cb.check);
            } else {
                glw::paintSunken(p, r, cr, cb.background.normal, cb.border.normal, atZoom(cb.bevel));
            }
        } else if (v.editor == Editor::Line || v.editor == Editor::Choice) {
            // the theme's field, sunk
            const glw::LineEditStyle& field = theme.lineEdit;
            const glw::Rect r = v.editorRect;
            glw::paintSunken(p, r, std::min(field.cornerRadius, r.height / 2), colors.field, colors.fieldBorder, atZoom(field.bevel));
            if (v.valueText) {
                const float room = std::max(0.0f, r.width - 12 - (v.editor == Editor::Choice ? 14 : 0));
                p.pushClip({r.x + 3, r.y, std::max(0.0f, r.width - 6 - (v.editor == Editor::Choice ? 14 : 0)), r.height});
                if (v.valueText->size().width > room) {
                    // longer than the box (as wide as it may be): as much as fits, then "..."
                    const glw::text::TextLayout cut = elidedLayout(v.valueText->text(), v.valueText->style(), room);
                    context.drawText(cut, {r.x + 6, r.y + (r.height - cut.size().height) / 2 + cut.opticalOffset()}, colors.fieldText);
                } else {
                    context.drawText(*v.valueText, {r.x + 6, r.y + (r.height - v.valueText->size().height) / 2 + v.valueText->opticalOffset()}, colors.fieldText);
                }
                p.popClip();
            }
            if (const auto box = v.swatchRect; box.width > 0) {
                if (v.type->name == "Font") {
                    p.fillRoundedRect(box, 4, colors.field);
                    p.strokeRoundedRect(box, 4, 1, colors.fieldBorder);
                    const float x = box.x + box.width / 2, y = box.y + box.height * .27f, r0 = box.width * .23f;
                    p.drawLine({x - r0, y}, {x + r0, y}, 2, colors.fieldText);
                    p.drawLine({x, y}, {x, y + 2 * r0}, 2, colors.fieldText);
                    p.drawLine({x - r0 * .5f, y + 2 * r0}, {x + r0 * .5f, y + 2 * r0}, 1, colors.fieldText);
                    continue;
                }
                const auto color = pinSwatch(v.value, theme);
                p.fillRoundedRect(box, 4, color.value_or(colors.field));
                p.strokeRoundedRect(box, 4, 1, colors.fieldBorder);
                if (!color) p.drawLine({box.x + 3, box.bottom() - 3}, {box.right() - 3, box.y + 3}, 1.5f, colors.mutedText);
            }
            if (v.editor == Editor::Choice) {
                const float x = r.right() - 9, y = r.y + r.height / 2;
                const glw::Point chevron[] = {{x - 3.5f, y - 1.75f}, {x, y + 1.75f}, {x + 3.5f, y - 1.75f}};
                p.drawPolyline(chevron, 1.3f, colors.mutedText);
            }
        }
    }
}

// ---- the mouse over it ----

int NodeView::addedOperandCount(glw::Point point) const {
    return operandText_ && operandRect_.contains(point) && operands_ < maximumOperands_ ? operands_ + 1 : 0;
}

bool NodeView::toggleAdvanced(glw::Point point) {
    if (!advancedText_ || !advancedRect_.contains(point)) return false;
    advancedOpen_ = !advancedOpen_;
    advancedHover_ = false;
    laidOut_ = false;
    invalidateLayout();
    invalidatePaint();
    graph_.invalidatePaint();
    return true;
}

void NodeView::onMouse(glw::MouseEvent& event) {
    // pressed, dragged, let go: the graph's (selecting, moving, linking)
    graph_.nodeMouse(*this, event);
    if (event.type != glw::MouseEventType::Move)
        return;
    std::optional<PinHit> pin = pinAt(event.position);
    const bool changed = pin.has_value() != hovered_.has_value() || (pin && (pin->name != hovered_->name || pin->dir != hovered_->dir)) || !hoveredBody_;
    hovered_ = std::move(pin);
    hoveredBody_ = true;
    const bool over = advancedText_ && advancedRect_.contains(event.position);
    if (changed || advancedHover_ != over)
        invalidatePaint();
    advancedHover_ = over;
}

void NodeView::onHoverChanged(bool hovered) {
    if (!hovered) {
        hovered_.reset();
        hoveredBody_ = false;
        advancedHover_ = false;
        invalidatePaint();
    }
}

std::optional<glw::ToolTip> NodeView::toolTipAt(glw::Point point) const {
    if (const Pin* v = pinAtPoint(point)) {
        const std::string name = v->label.empty() ? v->name : v->label;
        glw::ToolTip tip{.title = glw::LocalizedText(v->typeName.empty() ? name : name + ": " + v->typeName), .text = glw::LocalizedText(v->doc)};
        // a run paused: its value
        std::string value;
        if (v->kind == fg::PinKind::Data && graph_.pinValue(id_, v->name, value))
            tip.note = glw::tr("Value: {value}").arg("value", tipValue(value));
        return tip;
    }
    if (!diagnostics_.empty())
        return glw::ToolTip{.title = glw::LocalizedText(title_), .text = glw::LocalizedText(diagnostics_)};
    if (titleRect_.contains(point))
        return glw::ToolTip{.title = glw::LocalizedText(title_), .text = glw::LocalizedText(nodeDoc(node_.def))};
    return std::nullopt;
}

} // namespace fged::gl
