// SPDX-License-Identifier: GPL-3.0-only
#include "Designer.hpp"
#include "ControlFont.hpp"
#include "ControlText.hpp"
#include "InitialTextEditor.hpp"
#include "FormFonts.hpp"
#include "DesignerPage.hpp"
#include "DesignerSearch.hpp"
#include <GLWidgets/Widgets/SearchField.hpp>
#include "FormChoices.hpp"
#include "FormLayoutView.hpp"
#include "Inspector.hpp"
#include "SlotFrame.hpp"
#include "FileIo.hpp"
#include <FlowGraphGLEditor/Icons.hpp>
#include <FlowGraphGLEditor/FontPicker.hpp>
#include <FlowGraph/Encoding.hpp>
#include <GLWidgets/Widgets/ImageView.hpp>
#include <GLWidgets/Charts/Chart.hpp>
#include <GLWidgets/Widgets/WindowFrame.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Action.hpp>
#include <GLWidgets/Widgets/Application.hpp>
#include <GLWidgets/Widgets/Button.hpp>
#include <GLWidgets/Widgets/CheckBox.hpp>
#include <GLWidgets/Widgets/CollapsiblePanel.hpp>
#include <GLWidgets/Widgets/ComboBox.hpp>
#include <GLWidgets/Widgets/ColorPicker.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/Docking.hpp>
#include <GLWidgets/Widgets/DragDrop.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/LineEdit.hpp>
#include <GLWidgets/Widgets/MenuBar.hpp>
#include <GLWidgets/Widgets/ScrollArea.hpp>
#include <GLWidgets/Widgets/SpinBox.hpp>
#include <GLWidgets/Widgets/ToolBar.hpp>
#include <GLWidgets/Widgets/TabView.hpp>
#include <GLWidgets/Widgets/TextEdit.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <type_traits>
#include <map>
#include <set>
#include <utility>
#include <filesystem>

namespace flowgui {
namespace {
using glw::tr;

void stack(glw::Widget& widget, glw::Orientation direction = glw::Orientation::Vertical) {
    widget.setLayout(std::make_unique<glw::StackLayout>(direction, 6.0f));
}

void error(glw::Widget& owner, const std::string& message) {
    glw::showMessage(owner, tr("FlowGUI Designer"), glw::LocalizedText(message), {tr("Close")});
}

constexpr char paletteDrag[] = "flowgraph/form-control-type";
constexpr char layoutDrag[] = "flowgraph/form-layout-type";
constexpr char dockDrag[] = "flowgraph/form-dock-widget";

class EditorSection final : public glw::CollapsiblePanel {
public:
    explicit EditorSection(Props props) : CollapsiblePanel(props), title_(std::move(props.title)) { insetContent(); }
    const glw::LocalizedText& heading() const { return title_; }
    void showMatches(bool searching, bool any) {
        if (searching) {
            if (!prior_) prior_ = expanded();
            if (any) setExpanded(true, false);
        } else if (prior_) {
            setExpanded(*prior_, false);
            prior_.reset();
        }
        setVisible(any);
    }

    glw::Size leastSize() const override {
        return {content().minimumLayoutSize().width, style().headerHeight};
    }

private:
    glw::LocalizedText title_;
    std::optional<bool> prior_;
    void insetContent() { content().setPadding({6, 4, 6, 6}); }
    void onStyleChanged() override {
        CollapsiblePanel::onStyleChanged();
        insetContent();
    }
};

enum class Glyph { Date, Time, Color, Gauge, Spark, Scatter, HeatMap, Histogram, Splitter, Status, Group, Overlay, Control, Button, Label, LineEdit, CheckBox, RadioButton, ComboBox, SpinBox, ProgressBar, Slider, Image, Spacer, Separator, Table, Tabs, Scroll, Panel, TextEdit, List, Tree,
                   MenuBar, Dock, LineChart, BarChart, PieChart, TreeMap, Grid, Horizontal, Vertical };

struct ChartRows {
    const char* key;
    const char* section;
    const char* name;
    const char* add;
    const char* parent;
};
constexpr ChartRows seriesRows{"series", "Series", "Series", "Add series", nullptr};
constexpr ChartRows sliceRows{"slices", "Slices", "Slice", "Add slice", "Parent slice"};
constexpr ChartRows tileRows{"tiles", "Tiles", "Tile", "Add tile", "Parent tile"};
constexpr ChartRows itemRows{"items", "Items", "Item", "Add item", nullptr};
constexpr ChartRows columnRows{"columns", "Columns", "Column", "Add column", nullptr};
constexpr ChartRows treeRows{"nodes", "Nodes", "Node", "Add node", "Parent node"};

class PaletteGlyph final : public glw::Widget {
public:
    explicit PaletteGlyph(Glyph glyph) : glyph_(glyph) {
        setMinimumSize({20, 20});
        setMaximumSize({20, 20});
        setAlignment(glw::Alignment::Start, glw::Alignment::Center);
        setHitTestVisible(false);
    }

private:
    void paint(glw::PaintContext& context) override {
        auto& painter = context.painter;
        const auto& palette = context.ui.theme.palette;
        const auto ink = palette.text;
        const auto accent = palette.accent;
        switch (glyph_) {
        case Glyph::Control:
            painter.strokeRoundedRect({3, 3, 14, 14}, 3, 1.5f, ink);
            painter.fillCircle({10, 10}, 2, accent);
            break;
        case Glyph::Button:
            painter.strokeRoundedRect({2, 5, 16, 10}, 3, 1.5f, ink);
            painter.drawLine({7, 10}, {13, 10}, 1.5f, accent);
            break;
        case Glyph::Label:
            painter.drawLine({5, 5}, {15, 5}, 1.6f, ink);
            painter.drawLine({10, 5}, {10, 15}, 1.6f, ink);
            painter.drawLine({7, 15}, {13, 15}, 1.6f, accent);
            break;
        case Glyph::Date:
            painter.strokeRoundedRect({2, 4, 16, 14}, 2, 1.4f, ink);
            painter.drawLine({2, 8}, {18, 8}, 1.4f, ink);
            for (float x : {6.0f, 14.0f}) painter.drawLine({x, 2}, {x, 6}, 2, accent);
            painter.fillRoundedRect({6, 11, 4, 4}, 1, accent);
            break;
        case Glyph::Time:
        case Glyph::Gauge:
            painter.strokeRoundedRect({2, 2, 16, 16}, 8, 1.5f, ink);
            if (glyph_ == Glyph::Time) painter.drawLine({10, 10}, {10, 5}, 1.5f, ink);
            painter.drawLine({10, 10}, {14, glyph_ == Glyph::Time ? 12.0f : 6.0f}, 1.8f, accent);
            painter.fillCircle({10, 10}, 2, accent);
            break;
        case Glyph::Color:
            painter.fillCircle({7, 12}, 5, {0.91f, 0.32f, 0.32f});
            painter.fillCircle({13, 12}, 5, {0.25f, 0.56f, 0.96f});
            painter.fillCircle({10, 7}, 5, {0.24f, 0.82f, 0.57f});
            break;
        case Glyph::Spark:
            painter.drawLine({1, 14}, {6, 8}, 1.6f, ink);
            painter.drawLine({6, 8}, {11, 12}, 1.6f, ink);
            painter.drawLine({11, 12}, {17, 5}, 1.6f, ink);
            painter.fillCircle({17, 5}, 2, accent);
            break;
        case Glyph::Scatter:
            for (auto pt : {glw::Point{4, 15}, glw::Point{6, 8}, glw::Point{11, 11}, glw::Point{16, 5}})
                painter.fillCircle(pt, 2, pt.x == 11 ? ink : accent);
            break;
        case Glyph::HeatMap:
            for (int i = 0; i < 9; ++i)
                painter.fillRoundedRect({2 + 6.0f * (i % 3), 2 + 6.0f * (i / 3), 4, 4}, 1, glw::mix(ink, accent, (i % 5) / 4.0f));
            break;
        case Glyph::Histogram:
            for (int i = 0; i < 5; ++i) {
                const float top = 3 + 4.0f * std::abs(i - 2);
                painter.fillRoundedRect({2 + i * 3.4f, top, 3, 17 - top}, 0.5f, i == 2 ? accent : ink);
            }
            break;
        case Glyph::Splitter:
            painter.strokeRoundedRect({2, 3, 16, 14}, 2, 1.4f, ink);
            painter.drawLine({10, 3}, {10, 17}, 1.5f, ink);
            painter.fillRoundedRect({8, 7, 4, 6}, 2, accent);
            break;
        case Glyph::Status:
            painter.strokeRoundedRect({2, 3, 16, 14}, 2, 1.4f, ink);
            painter.drawLine({3, 12}, {17, 12}, 1.2f, ink);
            painter.drawLine({4, 14.5f}, {11, 14.5f}, 1.6f, accent);
            break;
        case Glyph::Group:
            painter.strokeRoundedRect({2, 6, 16, 11}, 2, 1.5f, ink);
            painter.drawLine({4, 3}, {11, 3}, 1.8f, accent);
            break;
        case Glyph::Overlay:
            painter.strokeRoundedRect({2, 3, 11, 10}, 2, 1.4f, ink);
            painter.fillRoundedRect({7, 8, 11, 10}, 2, accent);
            break;
        case Glyph::LineEdit:
            painter.strokeRoundedRect({2, 5, 16, 10}, 2, 1.4f, ink);
            painter.drawLine({7, 7}, {7, 13}, 1.5f, accent);
            painter.drawLine({10, 11}, {15, 11}, 1.2f, ink);
            break;
        case Glyph::CheckBox: {
            painter.strokeRoundedRect({3, 3, 14, 14}, 3, 1.4f, ink);
            constexpr std::array check{glw::Point{6, 10}, glw::Point{9, 13}, glw::Point{14, 7}};
            painter.drawPolyline(check, 1.7f, accent);
            break;
        }
        case Glyph::RadioButton:
            painter.strokeRoundedRect({2, 4, 12, 12}, 6, 1.4f, ink);
            painter.fillCircle({8, 10}, 3.5f, accent);
            painter.drawLine({16, 10}, {19, 10}, 1.6f, ink);
            break;
        case Glyph::ComboBox:
        case Glyph::SpinBox:
            painter.strokeRoundedRect({2, 5, 16, 10}, 2, 1.3f, ink);
            painter.drawLine({11, 6}, {11, 14}, 1, ink);
            painter.drawLine({13, 9}, {15, 11}, 1.2f, accent);
            painter.drawLine({15, 11}, {17, 9}, 1.2f, accent);
            if (glyph_ == Glyph::SpinBox) painter.drawLine({5, 10}, {9, 10}, 1.4f, accent);
            break;
        case Glyph::ProgressBar:
            painter.strokeRoundedRect({1, 6, 18, 8}, 3, 1.2f, ink);
            painter.fillRoundedRect({3, 8, 10, 4}, 1.5f, accent);
            break;
        case Glyph::Slider:
            painter.drawLine({2, 10}, {18, 10}, 2, ink);
            painter.drawLine({2, 10}, {12, 10}, 2, accent);
            painter.fillCircle({12, 10}, 4, accent);
            painter.fillCircle({12, 10}, 1.5f, palette.onAccent);
            break;
        case Glyph::Image:
            painter.strokeRoundedRect({2, 3, 16, 14}, 2, 1.4f, ink);
            painter.fillCircle({13, 7}, 2, accent);
            painter.drawLine({4, 14}, {8, 9}, 1.6f, ink);
            painter.drawLine({8, 9}, {13, 14}, 1.6f, ink);
            break;
        case Glyph::Spacer:
            painter.drawLine({2, 4}, {2, 16}, 1.4f, ink);
            painter.drawLine({18, 4}, {18, 16}, 1.4f, ink);
            painter.drawLine({4, 10}, {16, 10}, 1.4f, accent);
            for (float y : {7.0f, 13.0f}) {
                painter.drawLine({4, 10}, {7, y}, 1.4f, accent);
                painter.drawLine({16, 10}, {13, y}, 1.4f, accent);
            }
            break;
        case Glyph::Separator:
            painter.drawLine({2, 10}, {18, 10}, 2, accent);
            painter.drawLine({5, 5}, {15, 5}, 1, ink);
            painter.drawLine({5, 15}, {15, 15}, 1, ink);
            break;
        case Glyph::Table:
            painter.strokeRoundedRect({2, 3, 16, 14}, 1.5f, 1.3f, ink);
            painter.drawLine({2, 7}, {18, 7}, 1.4f, accent);
            painter.drawLine({2, 12}, {18, 12}, 1.0f, ink);
            painter.drawLine({9, 7}, {9, 17}, 1.0f, ink);
            break;
        case Glyph::Tabs:
            painter.strokeRoundedRect({2, 7, 16, 10}, 1.5f, 1.3f, ink);
            painter.fillRoundedRect({3, 3, 7, 5}, 1.4f, accent);
            painter.strokeRoundedRect({11, 4, 6, 3}, 1, 1, ink);
            break;
        case Glyph::Panel:
            painter.strokeRoundedRect({2, 3, 16, 14}, 2, 1.4f, ink);
            painter.drawLine({3, 9}, {17, 9}, 1, ink);
            painter.drawLine({5, 5}, {7, 7}, 1.6f, accent);
            painter.drawLine({7, 7}, {9, 5}, 1.6f, accent);
            break;
        case Glyph::Scroll:
            painter.strokeRoundedRect({2, 3, 16, 14}, 2, 1.4f, ink);
            painter.drawLine({6, 7}, {10, 7}, 1.3f, ink);
            painter.drawLine({6, 12}, {10, 12}, 1.3f, ink);
            painter.drawLine({14, 6}, {14, 14}, 1.0f, ink);
            painter.fillRoundedRect({12.5f, 8, 3, 4}, 1, accent);
            break;
        case Glyph::TextEdit:
        case Glyph::List:
        case Glyph::Tree:
            for (int i = 0; i < 3; ++i) {
                const float y = 5 + static_cast<float>(i) * 5;
                const float x = glyph_ == Glyph::Tree && i > 0 ? 9.0f : 5.0f;
                painter.drawLine({x, y}, {i == 2 ? 15.0f : 17.0f, y}, 1.3f, ink);
                if (glyph_ == Glyph::List)
                    painter.fillRoundedRect({2, y - 1, 2, 2}, 0.7f, accent);
            }
            if (glyph_ == Glyph::Tree) {
                painter.drawLine({4, 7}, {4, 15}, 1.1f, accent);
                painter.drawLine({4, 10}, {7, 10}, 1.1f, accent);
                painter.drawLine({4, 15}, {7, 15}, 1.1f, accent);
            }
            break;
        case Glyph::MenuBar:
            painter.strokeRoundedRect({2, 4, 16, 12}, 2, 1.4f, ink);
            painter.drawLine({2, 9}, {18, 9}, 1.4f, ink);
            painter.drawLine({5, 6.5f}, {8, 6.5f}, 1.2f, accent);
            painter.drawLine({11, 6.5f}, {15, 6.5f}, 1.2f, accent);
            break;
        case Glyph::Dock:
            painter.strokeRoundedRect({2, 3, 16, 14}, 2, 1.4f, ink);
            painter.drawLine({12, 3}, {12, 17}, 1.4f, ink);
            painter.fillRoundedRect({13.5f, 5, 2.5f, 10}, 1, accent);
            break;
        case Glyph::LineChart: {
            constexpr std::array axes{glw::Point{3, 3}, glw::Point{3, 17}, glw::Point{18, 17}};
            constexpr std::array points{glw::Point{5, 13}, glw::Point{9, 9}, glw::Point{12, 11}, glw::Point{17, 5}};
            painter.drawPolyline(axes, 1.3f, ink);
            painter.drawPolyline(points, 1.7f, accent);
            break;
        }
        case Glyph::BarChart:
            painter.drawLine({3, 3}, {3, 17}, 1.4f, ink);
            painter.drawLine({3, 17}, {17, 17}, 1.4f, ink);
            painter.fillRoundedRect({5, 10, 3, 5}, 1, accent);
            painter.fillRoundedRect({9, 5, 3, 10}, 1, accent);
            painter.fillRoundedRect({13, 8, 3, 7}, 1, accent);
            break;
        case Glyph::PieChart:
            painter.fillArc({10, 10}, 0, 7, 0, 4.71f, 0.65f, ink);
            painter.fillArc({10, 10}, 0, 7, 4.71f, 1.57f, 0.65f, accent);
            break;
        case Glyph::TreeMap:
            painter.strokeRoundedRect({2, 3, 16, 14}, 2, 1.3f, ink);
            painter.drawLine({9, 3}, {9, 17}, 1.3f, ink);
            painter.drawLine({9, 10}, {18, 10}, 1.3f, ink);
            painter.fillRoundedRect({4, 5, 3, 10}, 1, accent);
            break;
        case Glyph::Grid:
            painter.strokeRoundedRect({3, 3, 14, 14}, 2, 1.5f, ink);
            painter.drawLine({10, 3}, {10, 17}, 1.3f, accent);
            painter.drawLine({3, 10}, {17, 10}, 1.3f, accent);
            break;
        case Glyph::Horizontal:
            painter.strokeRoundedRect({3, 4, 5, 12}, 1.5f, 1.5f, ink);
            painter.strokeRoundedRect({11, 4, 6, 12}, 1.5f, 1.5f, accent);
            break;
        case Glyph::Vertical:
            painter.strokeRoundedRect({4, 3, 12, 5}, 1.5f, 1.5f, ink);
            painter.strokeRoundedRect({4, 11, 12, 6}, 1.5f, 1.5f, accent);
            break;
        }
    }
    Glyph glyph_;
};

class DragHandle final : public glw::Widget {
public:
    DragHandle(glw::DragData data, std::function<void()> selected)
        : data_(std::move(data)), selected_(std::move(selected)) {}
    const std::string& key() const { return data_.content; }
    std::function<void()> clicked;
    std::function<void(glw::Widget&, glw::Point)> contextMenu;
    glw::Size leastSize() const override {
        const auto& child = *children().front();
        auto least = child.leastSize();
        if (!data_.content.starts_with("form:")) least.width = std::max(least.width, child.desiredSize().width);
        return {least.width + padding().horizontal(), least.height + padding().vertical()};
    }
private:
    void paint(glw::PaintContext& context) override {
        const glw::Rect rect{0, 0, size().width, size().height};
        const auto& palette = context.ui.theme.palette;
        if (hovered() || press_) context.painter.fillRoundedRect(rect, 4, press_ ? palette.pressed : palette.hover);
    }
    void onHoverChanged(bool) override { invalidatePaint(); }
    std::optional<glw::platform::Cursor> cursorAt(glw::Point) const override {
        return glw::platform::Cursor::Move;
    }
    void onPreviewMouse(glw::MouseEvent& event) override {
        if (contextMenu && event.type == glw::MouseEventType::Press && event.button == glw::platform::MouseButton::Right) {
            event.handled = true;
            contextMenu(*this, event.position);
            return;
        }
        if (event.type != glw::MouseEventType::Press || event.button != glw::platform::MouseButton::Left) return;
        event.handled = true;
        press_ = event.position;
        invalidatePaint();
        if (selected_) selected_();
    }
    void onMouse(glw::MouseEvent& event) override {
        if (event.type == glw::MouseEventType::Release) {
            const bool click = press_.has_value() && event.button == glw::platform::MouseButton::Left;
            press_.reset();
            invalidatePaint();
            if (click && clicked) clicked();
        }
        if (event.type == glw::MouseEventType::Move && press_ &&
            std::hypot(event.position.x - press_->x, event.position.y - press_->y) > 5.0f && root()) {
            press_.reset();
            invalidatePaint();
            event.handled = root()->startDrag({.data = data_});
        }
    }
    glw::DragData data_;
    std::function<void()> selected_;
    std::optional<glw::Point> press_;
};

class LayoutSurface final : public glw::Widget {
public:
    using Drop = std::function<void(glw::DragData, DropLocation)>;
    LayoutSurface(const Form& form, std::string container, Drop drop, std::function<void()> select,
                  std::function<void()> remove)
        : form_(form), container_(std::move(container)), drop_(std::move(drop)),
          select_(std::move(select)), remove_(std::move(remove)) {
        setFocusable(container_.empty());
    }
    void setSelected(bool selected) {
        selected_ = selected;
        invalidatePaint();
    }
private:
    void onMouse(glw::MouseEvent& event) override {
        if (event.type == glw::MouseEventType::Press && event.button == glw::platform::MouseButton::Left) {
            event.handled = true;
            if (!container_.empty()) press_ = event.position;
            select_();
        } else if (event.type == glw::MouseEventType::Release) {
            press_.reset();
        } else if (event.type == glw::MouseEventType::Move && press_ && root() &&
                   std::hypot(event.position.x - press_->x, event.position.y - press_->y) > 5.0f) {
            press_.reset();
            event.handled = root()->startDrag({.data = {formItemDrag, container_}});
        }
    }
    void onKey(glw::KeyEvent& event) override {
        if (event.pressed && event.key == glw::platform::Key::Delete &&
            event.modifiers == glw::platform::KeyModifiers::None) {
            event.handled = true;
            remove_();
        }
    }
    glw::DropAction action(const glw::DragData& data, const DropLocation& where) const {
        if (data.format == paletteDrag || data.format == layoutDrag)
            return form_.canAdd(where) ? glw::DropAction::Copy : glw::DropAction::None;
        if (data.format == formItemDrag && form_.canMove(data.content, where)) return glw::DropAction::Move;
        return glw::DropAction::None;
    }
    std::optional<DropLocation> locationAt(glw::Point point, const glw::DragData& data) const {
        const auto* layout = form_.layout(container_);
        if (!layout) return {};
        const auto* dragged = data.format == formItemDrag ? form_.find(data.content) : nullptr;
        if (data.format == dockDrag || (dragged && dragged->dock)) return {};
        if (layout->kind == LayoutKind::Grid) {
            for (size_t i = 0; i < children().size(); ++i)
                if (children()[i]->bounds().width > 0 && children()[i]->bounds().height > 0 && children()[i]->bounds().inflated(2).contains(point))
                    return DropLocation{container_, {static_cast<int>(i) / layout->columns, static_cast<int>(i) % layout->columns}};
            return {};
        }
        if (layout->kind == LayoutKind::Overlay) return DropLocation{.container = container_, .index = children().size()};
        const auto before = [&](const auto& child) {
            const auto center = child->bounds().center();
            if (layout->kind == LayoutKind::Vertical) return point.y < center.y;
            return rightToLeft() ? point.x > center.x : point.x < center.x;
        };
        const auto index = std::ranges::find_if(children(), before) - children().begin();
        return DropLocation{.container = container_, .index = static_cast<size_t>(index)};
    }
    glw::DropAction onDragOver(const glw::DragEvent& event) override {
        const auto where = locationAt(event.position, event.data);
        const auto accept = where ? action(event.data, *where) : glw::DropAction::None;
        const auto target = accept != glw::DropAction::None ? where : std::nullopt;
        if (target_ != target) {
            target_ = target;
            invalidatePaint();
        }
        return accept;
    }
    glw::DropAction onDrop(const glw::DragEvent& event) override {
        const auto where = locationAt(event.position, event.data);
        const auto accept = where ? action(event.data, *where) : glw::DropAction::None;
        if (accept != glw::DropAction::None) drop_(event.data, *where);
        return accept;
    }
    void onDragLeave() override {
        target_.reset();
        invalidatePaint();
    }
    void paintOver(glw::PaintContext& context) override {
        const auto* layout = form_.layout(container_);
        if (!layout) return;
        const auto& palette = context.ui.theme.palette;
        if (!container_.empty())
            context.painter.strokeRoundedRect({1, 1, size().width - 2, size().height - 2}, 4,
                                             selected_ ? 1.5f : 1.0f, selected_ ? palette.accent : palette.border);
        if (layout->kind == LayoutKind::Grid) {
            for (size_t i = 0; i < children().size(); ++i) {
                if (children()[i]->bounds().width <= 0 || children()[i]->bounds().height <= 0) continue;
                const Cell cell{static_cast<int>(i) / layout->columns, static_cast<int>(i) % layout->columns};
                const bool targeted = target_ && target_->cell == cell;
                context.painter.strokeRoundedRect(children()[i]->bounds().inflated(-0.5f), 4, targeted ? 2.0f : 1.0f,
                                                 targeted ? palette.accent : palette.border);
            }
            return;
        }
        const auto rect = padding().deflate({0, 0, size().width, size().height}, rightToLeft());
        if (children().empty())
            context.painter.strokeRoundedRect(rect.inflated(-0.5f), 4, 1, palette.border);
        if (!target_) return;
        if (layout->kind == LayoutKind::Overlay) {
            context.painter.strokeRoundedRect(rect.inflated(-1), 4, 2, palette.accent);
            return;
        }
        const bool atEnd = target_->index == children().size();
        const auto edge = children().empty() ? rect.inflated(-4) :
            children()[atEnd ? children().size() - 1 : target_->index]->bounds();
        if (layout->kind == LayoutKind::Vertical) {
            const float y = atEnd && !children().empty() ? edge.bottom() : edge.top();
            context.painter.drawLine({rect.left() + 3, y}, {rect.right() - 3, y}, 2, palette.accent);
        } else {
            const bool right = (atEnd && !children().empty()) != rightToLeft();
            const float x = right ? edge.right() : edge.left();
            context.painter.drawLine({x, rect.top() + 3}, {x, rect.bottom() - 3}, 2, palette.accent);
        }
    }
    const Form& form_;
    std::string container_;
    Drop drop_;
    std::function<void()> select_;
    std::function<void()> remove_;
    bool selected_ = false;
    std::optional<glw::Point> press_;
    std::optional<DropLocation> target_;
};

class DockDropSurface final : public glw::Widget {
public:
    DockDropSurface(const Form& form, std::string container, LayoutSurface::Drop drop)
        : form_(form), container_(std::move(container)), drop_(std::move(drop)) { setStretch(1); }

private:
    using Side = glw::DockSide;

    std::array<Side, 4> sides() const {
        const auto left = rightToLeft() ? Side::End : Side::Start;
        const auto right = rightToLeft() ? Side::Start : Side::End;
        return {right, left, Side::Top, Side::Bottom};
    }

    Side sideAt(glw::Point point) const {
        const auto bounds = size();
        const float x = point.x / std::max(1.0f, bounds.width);
        const float y = point.y / std::max(1.0f, bounds.height);
        const std::array distances{1 - x, x, y, 1 - y};
        return sides()[std::ranges::min_element(distances) - distances.begin()];
    }

    bool nearEdge(glw::Point point) const {
        const auto [width, height] = size();
        const glw::Rect bounds{0, 0, width, height};
        const float rim = std::min({12.0f, width / 8, height / 8});
        return bounds.contains(point) && !bounds.inflated(-rim).contains(point);
    }

    glw::DropAction dockAction(const glw::DragData& data, Side side) const {
        const DropLocation where{.container = container_, .dockSide = side};
        if (data.format == dockDrag && form_.canAddDock(container_)) return glw::DropAction::Copy;
        if (data.format == formItemDrag) {
            const auto* item = form_.find(data.content);
            if (item && item->dock && form_.canMove(item->id, where)) return glw::DropAction::Move;
        }
        return glw::DropAction::None;
    }

    glw::DropAction onDragOver(const glw::DragEvent& event) override {
        const auto side = sideAt(event.position);
        const auto action = dockAction(event.data, side);
        if (action != glw::DropAction::None) {
            const auto point = mapToRoot(event.position);
            // Keep the enclosing layout's outer edge reachable when its dock already fills that side.
            for (auto* parent = this->parent(); parent; parent = parent->parent()) {
                const auto* outer = dynamic_cast<const DockDropSurface*>(parent);
                if (!outer) continue;
                const auto local = outer->mapFromRoot(point);
                if (outer->nearEdge(local) && outer->dockAction(event.data, outer->sideAt(local)) != glw::DropAction::None)
                    return glw::DropAction::None;
            }
        }
        const auto target = action == glw::DropAction::None ? std::nullopt : std::optional{side};
        if (target_ != target) {
            target_ = target;
            invalidatePaint();
        }
        return action;
    }

    glw::DropAction onDrop(const glw::DragEvent& event) override {
        if (!target_) return glw::DropAction::None;
        drop_(event.data, {.container = container_, .dockSide = target_});
        return event.data.format == dockDrag ? glw::DropAction::Copy : glw::DropAction::Move;
    }

    void onDragLeave() override {
        target_.reset();
        invalidatePaint();
    }

    void paintOver(glw::PaintContext& context) override {
        if (!target_) return;
        const auto& palette = context.ui.theme.palette;
        auto& painter = context.painter;
        const auto [width, height] = size();
        const float badge = std::min({28.0f, width / 5, height / 5});
        if (badge <= 1) return;
        const auto order = sides();
        const float half = badge / 2;
        constexpr float inset = 6;
        const std::array<glw::Rect, 4> guides{{
            {width - badge - inset, height / 2 - half, badge, badge},
            {inset, height / 2 - half, badge, badge},
            {width / 2 - half, inset, badge, badge},
            {width / 2 - half, height - badge - inset, badge, badge}
        }};
        const auto selected = std::ranges::find(order, *target_) - order.begin();
        constexpr float share = DockPlacement{}.share;
        const std::array<glw::Rect, 4> zones{{
            {width * (1 - share), 0, width * share, height},
            {0, 0, width * share, height},
            {0, 0, width, height * share},
            {0, height * (1 - share), width, height * share}
        }};
        auto tint = palette.accent;
        tint.a = 0.22f;
        painter.fillRoundedRect(zones[selected].inflated(-1), 5, tint);
        for (std::size_t i = 0; i < guides.size(); ++i) {
            const auto& guide = guides[i];
            const bool active = order[i] == target_;
            const auto ink = active ? palette.onAccent : palette.accent;
            painter.fillRoundedRect(guide, 5, active ? palette.accent : palette.surface);
            painter.strokeRoundedRect(guide, 5, 1, palette.accent);
            const auto frame = guide.inflated(-badge * 0.24f);
            painter.strokeRoundedRect(frame, 2, 1, ink);
            auto pane = frame.inflated(-2);
            if (i < 2) {
                if (i == 0) pane.x += pane.width / 2;
                pane.width /= 2;
            } else {
                if (i == 3) pane.y += pane.height / 2;
                pane.height /= 2;
            }
            painter.fillRoundedRect(pane, 1, ink);
        }
    }

    const Form& form_;
    std::string container_;
    LayoutSurface::Drop drop_;
    std::optional<Side> target_;
};

class DesignerDockArea final : public glw::DockArea {
public:
    DesignerDockArea(std::function<void(const std::string&)> select,
                     std::function<void(const std::string&, bool)> tabHidden)
        : select_(std::move(select)), tabHidden_(std::move(tabHidden)) {}
private:
    void onPreviewMouse(glw::MouseEvent& event) override {
        if (event.type != glw::MouseEventType::Press) return;
        for (const auto& id : panelIds()) {
            auto* tabs = tabsOf(id);
            if (!tabs || tabs->area() != this) continue;
            const auto point = tabs->mapFromRoot(mapToRoot(event.position));
            if (tabs->tabBarHidden() && tabs->revealCorner().inflated(3).contains(point) &&
                event.button == glw::platform::MouseButton::Left) {
                event.handled = true;
                tabHidden_(id, false);
                return;
            }
            if (tabs->toolbarOnly() && event.button == glw::platform::MouseButton::Left &&
                glw::Rect{0, tabs->barHeight(), tabs->size().width, tabs->size().height - tabs->barHeight()}.contains(point)) {
                event.handled = true;
                select_(id);
                return;
            }
            if (!glw::Rect{0, 0, tabs->size().width, tabs->barHeight()}.contains(point)) continue;
            event.handled = true;
            if (event.button == glw::platform::MouseButton::Left) {
                grab_ = std::pair{id, event.position};
                select_(id);
            } else if (event.button == glw::platform::MouseButton::Right) {
                glw::showContextMenu(*this, event.position, {{.text = tr("Hide tab bar"),
                    .onTriggered = [tabHidden = tabHidden_, id] { tabHidden(id, true); },
                    .icon = fged::gl::studioIcon("tabbar-hide")}});
            }
            return;
        }
    }
    void onMouse(glw::MouseEvent& event) override {
        if (event.type == glw::MouseEventType::Release) grab_.reset();
        if (event.type == glw::MouseEventType::Move && grab_ && root() &&
            std::hypot(event.position.x - grab_->second.x, event.position.y - grab_->second.y) > 5) {
            auto id = std::exchange(grab_, std::nullopt)->first;
            event.handled = root()->startDrag({.data = {formItemDrag, std::move(id)}});
        }
    }
    std::function<void(const std::string&)> select_;
    std::function<void(const std::string&, bool)> tabHidden_;
    std::optional<std::pair<std::string, glw::Point>> grab_;
};

class DesignMenuBar final : public glw::Widget {
public:
    DesignMenuBar(bool titleBar, std::function<void()> select) : titleBar_(titleBar), select_(std::move(select)) {
        stack(*this, glw::Orientation::Horizontal);
        setPadding({6, 3, 6, 3});
        setAlignment(glw::Alignment::Stretch, glw::Alignment::Start);
        setSizePolicy(glw::SizePolicy::Expanding, glw::SizePolicy::Fixed);
    }
    void setSelected(bool selected) {
        selected_ = selected;
        invalidatePaint();
    }
private:
    void onPreviewMouse(glw::MouseEvent& event) override {
        if (event.type == glw::MouseEventType::Press && event.button == glw::platform::MouseButton::Left) select_();
    }
    void paint(glw::PaintContext& context) override {
        const auto& palette = context.ui.theme.palette;
        const auto bounds = glw::Rect{0, 0, size().width, size().height};
        context.painter.fillRoundedRect(bounds, 4, titleBar_ ? palette.titleBar : palette.layer);
        context.painter.strokeRoundedRect(bounds.inflated(-0.5f), 4, 1, selected_ ? palette.accent : palette.border);
    }
    bool titleBar_;
    bool selected_ = false;
    std::function<void()> select_;
};

class DesignTabs final : public FormTabView {
public:
    DesignTabs(const FormLayout& layout, const ItemView& create, std::function<void()> select)
        : FormTabView(layout, create), select_(std::move(select)) {}
private:
    void onPreviewMouse(glw::MouseEvent& event) override {
        if (event.type != glw::MouseEventType::Press || event.button != glw::platform::MouseButton::Left) return;
        for (std::size_t i = 0; i < count(); ++i)
            if (tabRect(i).contains(event.position)) { select_(); break; }
    }
    std::function<void()> select_;
};

// An incomplete value remains editable, but never looks like a saved one.
class PropertyEdit : public glw::LineEdit {
public:
    using Parse = std::function<std::optional<fg::Json>(const std::string&)>;
    PropertyEdit(std::string initial, Parse parse, std::function<void(fg::Json)> apply, bool live = true)
        : accepted_(std::move(initial)), parse_(std::move(parse)), apply_(std::move(apply)) {
        setText(accepted_);
        setOnChanged([this, live](const auto&) { validate(live); });
        setOnSubmit([this](const auto&) { if (!validate(true)) selectAll(); });
    }
    const std::string& editKey() const { return editKey_; }
    void choose(std::string value) {
        setText(std::move(value));
        validate(true);
    }
private:
    bool validate(bool commit) {
        auto value = parse_(text());
        invalid_ = !value && text() != accepted_;
        invalidatePaint();
        if (value && commit && text() != accepted_) {
            accepted_ = text();
            apply_(std::move(*value));
        }
        return !invalid_;
    }
    void onFocusChanged(bool focused) override {
        glw::LineEdit::onFocusChanged(focused);
        if (!focused && text() != accepted_ && !validate(true)) {
            invalid_ = false;
            setText(accepted_);
        }
    }
    void paint(glw::PaintContext& context) override {
        glw::LineEdit::paint(context);
        if (invalid_) context.painter.strokeRoundedRect({1, 1, size().width - 2, size().height - 2},
            style().cornerRadius, 2, context.ui.theme.textEdit.error);
    }
    inline static size_t nextKey_ = 0;
    const std::string editKey_ = "property:" + std::to_string(++nextKey_);
    std::string accepted_;
    Parse parse_;
    std::function<void(fg::Json)> apply_;
    bool invalid_ = false;
};

// Keep the literal editor for automatic colors and palette references.
class PropertySwatch final : public glw::ColorPicker {
public:
    explicit PropertySwatch(std::string value) : ColorPicker(Props{.alpha = true, .showHex = false}), value_(std::move(value)) {
        setFixedWidth(32);
        setToolTip(tr("Color Picker"));
    }
    void display(std::string value) {
        value_ = std::move(value);
        refresh();
    }
private:
    void onRootChanged() override { ColorPicker::onRootChanged(); refresh(); }
    void onStyleChanged() override { ColorPicker::onStyleChanged(); refresh(); }
    void refresh() {
        if (auto ui = context()) setColor(propertyColor(value_, *ui).value_or(ui->theme.palette.accent));
    }
    void paint(glw::PaintContext& ctx) override {
        ColorPicker::paint(ctx);
        if (value_.empty()) {
            const glw::Point a{5, size().height - 5}, b{size().width - 5, 5};
            ctx.painter.drawLine(a, b, 3, {0, 0, 0, .6f});
            ctx.painter.drawLine(a, b, 1.5f, {1, 1, 1});
        }
    }
    std::string value_;
};

// A prefix may name another action. Validate while typing and commit the whole key.
class KeyEdit final : public PropertyEdit {
public:
    KeyEdit(std::string initial, std::function<bool(const std::string&)> available, std::function<void(fg::Json)> apply)
        : PropertyEdit(std::move(initial), [available = std::move(available)](const std::string& key) -> std::optional<fg::Json> {
            if (key.find_first_not_of(" \t") == std::string::npos || key.find_first_of("\x1d\x1e\x1f") != std::string::npos ||
                !available(key)) return {};
            return fg::Json(key);
        }, std::move(apply), false) {
        setToolTip(tr("Enter a unique, non-empty key."));
    }
};

class PropertyGrid final : public glw::Widget {
public:
    explicit PropertyGrid(std::vector<glw::GridColumn> columns = {{.stretch = 1, .minimum = 99}, {.stretch = 1.2f, .minimum = 122}},
                          bool header = false)
        : columns_(std::move(columns)), header_(header) {
        setLayout(std::make_unique<glw::GridLayout>(columns_, columnGap, rowGap));
    }

    glw::Size leastSize() const override {
        std::vector<float> widths;
        for (const auto& column : columns_) widths.push_back(column.minimum);
        float height = 0, rowHeight = 0;
        for (std::size_t i = 0; i < children().size(); ++i) {
            if (!children()[i]->visible()) continue;
            const auto cell = children()[i]->minimumLayoutSize();
            const auto column = i % columns_.size();
            widths[column] = std::max(widths[column], cell.width);
            rowHeight = std::max(rowHeight, cell.height);
            if (column + 1 == columns_.size()) {
                height += rowHeight + (i + 1 < children().size() ? rowGap : 0.0f);
                rowHeight = 0;
            }
        }
        float width = columnGap * static_cast<float>(columns_.size() - 1);
        for (float value : widths) width += value;
        return {width, height};
    }

    bool filter(const std::function<bool(const glw::Widget&)>& matches) {
        const auto cells = children();
        const auto columns = columns_.size();
        const auto rowMatches = [&](size_t start) {
            for (size_t i = start; i < std::min(cells.size(), start + columns); ++i)
                if (matches(*cells[i])) return true;
            return false;
        };
        const bool all = header_ && rowMatches(0);
        bool any = false;
        for (size_t row = header_ ? columns : 0; row < cells.size(); row += columns) {
            const bool show = all || rowMatches(row);
            any |= show;
            for (size_t i = row; i < std::min(cells.size(), row + columns); ++i) cells[i]->setVisible(show);
        }
        setVisible(any);
        return any;
    }

    void addRow(glw::LocalizedText label, std::unique_ptr<glw::Widget> value) {
        addLabel(std::move(label));
        addCell(std::move(value));
    }

    void addLabel(glw::LocalizedText text, bool muted = false) {
        auto label = std::make_unique<glw::Label>(glw::Label::Props{.text = std::move(text), .muted = muted, .wrap = true});
        label->setPadding({4, 4, 0, 4});
        addCell(std::move(label));
    }

    void addCell(std::unique_ptr<glw::Widget> widget) {
        widget->setAlignment(glw::Alignment::Stretch, glw::Alignment::Center);
        add(std::move(widget));
    }

private:
    static constexpr float columnGap = 6.0f, rowGap = 3.0f;
    std::vector<glw::GridColumn> columns_;
    bool header_;

    void paint(glw::PaintContext& context) override {
        const auto& palette = context.ui.theme.palette;
        const auto& cells = children();
        float bottom = 0;
        for (std::size_t i = 0; i < cells.size(); ++i) {
            if (!cells[i]->visible()) continue;
            bottom = std::max(bottom, cells[i]->bounds().bottom());
            if ((i + 1) % columns_.size() != 0) continue;
            if (header_ && i + 1 == columns_.size())
                context.painter.fillRoundedRect({0, 0, size().width, bottom}, 3, palette.surface);
            if (i + 1 < cells.size())
                context.painter.drawLine({0, bottom + rowGap / 2}, {size().width, bottom + rowGap / 2}, 1, palette.border);
            bottom = 0;
        }
    }
};

// Both numeric edits and drag previews use the same mode and range. Programmatic
// changes to the controls do not call the user's change handler.
class SlotAxisEditor final : public glw::Widget {
public:
    using Apply = std::function<void(SlotMode, std::optional<float>)>;
    SlotAxisEditor(bool across, LayoutKind parent, Apply apply) : across_(across), parent_(parent) {
        stack(*this);
        mode_ = &add(std::make_unique<glw::ComboBox>(glw::ComboBox::Props{
            .items = {tr("Automatic"), tr("Fit to Content"), tr("Fixed"), tr("Fill")},
            .onChanged = [apply](std::size_t index) { apply(static_cast<SlotMode>(index), {}); }
        }));
        number_ = &add(std::make_unique<glw::Widget>());
        stack(*number_, glw::Orientation::Horizontal);
        amount_ = &number_->add(std::make_unique<glw::SpinBox>());
        amount_->setStretch(1);
        amount_->setOnChanged([this, apply](double value) {
            apply(static_cast<SlotMode>(mode_->current()), static_cast<float>(value));
        });
        unit_ = &number_->add(std::make_unique<glw::Label>());
        unit_->setAlignment(glw::Alignment::Start, glw::Alignment::Center);
    }

    using SetBound = std::function<void(bool, std::optional<float>)>;
    void addLimits(PropertyGrid& grid, const SetBound& apply) {
        minimum_.addTo(grid, across_ ? tr("Minimum width") : tr("Minimum height"), true, apply);
        maximum_.addTo(grid, across_ ? tr("Maximum width") : tr("Maximum height"), false, apply);
    }

    void sync(const Placement& slot) {
        const auto& limits = across_ ? slot.widthLimits : slot.heightLimits;
        minimum_.sync(limits.minimum, 1, limits.clamp(SlotLimits::maxSize));
        maximum_.sync(limits.maximum, limits.clamp(1), SlotLimits::maxSize);
        const auto mode = slot.mode(across_, parent_);
        mode_->setCurrent(static_cast<std::size_t>(mode));
        const bool fixed = mode == SlotMode::Fixed;
        const bool weighted = mode == SlotMode::Fill &&
            parent_ == (across_ ? LayoutKind::Horizontal : LayoutKind::Vertical);
        number_->setVisible(fixed || weighted);
        if (!fixed && !weighted) return;
        amount_->setDecimals(fixed ? 0 : 1);
        amount_->setStep(fixed ? 1 : 0.1);
        amount_->setRange(fixed ? limits.clamp(1) : 0.1, fixed ? limits.clamp(SlotLimits::maxSize) : maxLayoutWeight);
        amount_->setValue(fixed ? limits.fixed : slot.stretch > 0 ? slot.stretch : 1);
        unit_->setText(fixed ? glw::LocalizedText("px") : tr("Weight"));
    }

private:
    struct Bound {
        glw::CheckBox* toggle;
        glw::SpinBox* number;

        void addTo(PropertyGrid& grid, glw::LocalizedText name, bool lower, const SetBound& apply) {
            auto row = std::make_unique<glw::Widget>();
            stack(*row, glw::Orientation::Horizontal);
            toggle = &row->add(std::make_unique<glw::CheckBox>());
            number = &row->add(std::make_unique<glw::SpinBox>());
            number->setStretch(1);
            toggle->setOnToggled([lower, apply](bool checked) {
                if (checked) apply(lower, {});
                else apply(lower, lower ? 0.0f : glw::unbounded);
            });
            number->setOnChanged([lower, apply](double value) { apply(lower, static_cast<float>(value)); });
            grid.addRow(std::move(name), std::move(row));
        }

        void sync(float value, float low, float high) const {
            const bool enabled = value > 0 && value < glw::unbounded;
            toggle->setChecked(enabled);
            number->setVisible(enabled);
            number->setRange(low, high);
            if (enabled) number->setValue(value);
        }
    };
    Bound minimum_, maximum_;
    bool across_;
    LayoutKind parent_;
    glw::ComboBox* mode_;
    glw::Widget* number_;
    glw::SpinBox* amount_;
    glw::Label* unit_;
};

class ActionRow final : public glw::ToolButton {
public:
    ActionRow(std::shared_ptr<glw::Action> action, std::function<void()> remove)
        : ToolButton(std::move(action), true), remove_(std::move(remove)) {
        for (const auto& child : children())
            if (auto* label = dynamic_cast<glw::Label*>(child.get())) label->setElide(true);
    }
    glw::Size leastSize() const override {
        const auto height = ToolButton::leastSize().height;
        return {height, height};
    }
private:
    void onPreviewMouse(glw::MouseEvent& event) override {
        if (event.type != glw::MouseEventType::Press || event.button != glw::platform::MouseButton::Right) return;
        event.handled = true;
        glw::showContextMenu(*this, event.position, {{.text = tr("Remove"), .onTriggered = remove_,
                                                     .icon = fged::gl::studioIcon("delete")}});
    }
    std::function<void()> remove_;
};

class ToolPanelScroll final : public glw::ScrollArea {
    std::optional<glw::Point> restore_;
public:
    void replace(std::unique_ptr<glw::Widget> content, bool keepPosition) {
        if (!keepPosition) restore_.reset();
        else if (!restore_) restore_ = offset();
        setContent(std::move(content));
    }
    void arrangeContent(const glw::Rect& rect) override {
        ScrollArea::arrangeContent(rect);
        if (restore_) setOffset(*std::exchange(restore_, std::nullopt));
    }
    glw::Size leastSize() const override {
        const auto own = ScrollArea::leastSize();
        const auto* panel = content();
        if (!panel) return own;
        const auto contentMinimum = panel->minimumLayoutSize();
        const auto margin = panel->margin(), inset = padding();
        // The inspector rows can scroll vertically. Keep a usable viewport and reserve the scrollbar's width.
        const float rowHeight = context() ? context()->theme.itemView.rowHeight : 26.0f;
        return {std::max(own.width, contentMinimum.width + margin.horizontal() + inset.horizontal() + style().width),
                std::max(own.height, std::min(contentMinimum.height + margin.vertical(), 2 * rowHeight) + inset.vertical())};
    }
};

class Designer final : public glw::DockArea {
public:
    Designer(glw::Application& app, Form& form, const ControlCatalog& catalog, DesignerCallbacks callbacks)
        : app_(app), form_(form), catalog_(catalog), callbacks_(std::move(callbacks)) {
        if (callbacks_.project) {
            auto tabs = std::make_unique<FormTabs>();
            formTabs_ = tabs.get();
            setCenter(std::move(tabs));
            showForm(callbacks_.activeForm());
            formTabs_->setOnCurrentChanged([this](auto index) {
                if (index && !syncingTabs_) openForm(pageAt(*index).id);
            });
            formTabs_->setOnCloseRequested([this](size_t index) {
                defer([this, id = pageAt(index).id] {
                    if (formTabs_->count() <= 1) return;
                    for (size_t i = 0; i < formTabs_->count(); ++i) {
                        if (pageAt(i).id != id) continue;
                        if (id == callbacks_.activeForm()) activatePage(pageAt(i ? i - 1 : 1).id);
                        formTabs_->removeTab(i);
                        formTabs_->setClosable(formTabs_->count() > 1);
                        return;
                    }
                });
            });
        } else {
            auto page = std::make_unique<FormPage>("");
            canvasHost_ = page->content();
            setCenter(std::move(page));
        }

        auto detailsPanel = std::make_unique<ToolPanelScroll>();
        details_ = detailsPanel.get();
        details_->setPadding(glw::Insets::all(8));
        auto& palette = addPanel({.id = "form-palette", .title = tr("Palette"), .content = makePalette()},
                                 center(), glw::DockSide::Start, 0.17f);
        if (callbacks_.project) {
            auto project = std::make_unique<ToolPanelScroll>();
            projectPanel_ = project.get();
            project->setPadding(glw::Insets::all(6));
            refreshProject();
            addPanel({.id = "form-project", .title = tr("Project"), .content = std::move(project)},
                     &palette, glw::DockSide::Top, .26f);
        }
        auto inspector = std::make_unique<Inspector>(
            [this](const std::string& id) { select(id); }, [this] { requestDelete(); },
            [this](const glw::DragData& data, const std::string& row, const std::string& parent, Inspector::DropPosition position) {
                return inspectorDestination(data, row, parent, position);
            },
            [this](glw::DragData data, DropLocation where) { postDrop(std::move(data), std::move(where)); });
        inspector_ = inspector.get();
        addPanel({.id = "form-inspector", .title = tr("Inspector"), .content = searchable(std::move(inspector), [this](const auto& text) {
            inspectorQuery_ = text;
            inspector_->refresh(form_, selection_, text);
        })},
                 &palette, glw::DockSide::Bottom, 0.48f);
        addPanel({.id = "form-details", .title = tr("Details"), .content = searchable(std::move(detailsPanel), [this](const auto& text) {
            detailsQuery_ = text;
            filterPanel(*details_, text);
        })},
                 center(), glw::DockSide::End, 0.32f);
        deleteAction_ = std::make_shared<glw::Action>(tr("Delete Item"), [this, alive = std::weak_ptr<int>(alive_)] {
            if (!alive.expired()) requestDelete();
        });
        refreshStructure();
        select({});
    }

    std::shared_ptr<glw::Action> rootLayoutAction() {
        return std::make_shared<glw::Action>(tr("Root Layout"), [this, alive = std::weak_ptr<int>(alive_)] {
            if (!alive.expired()) select({});
        });
    }

    std::shared_ptr<glw::Action> importAction() {
        return std::make_shared<glw::Action>(tr("Import Form"), [this, alive = std::weak_ptr<int>(alive_)] {
            if (!alive.expired()) transferForm();
        });
    }

    std::shared_ptr<glw::Action> deleteAction() const { return deleteAction_; }
    void restored() {
        if (callbacks_.pluginForms && pluginCount_ != callbacks_.pluginForms->files().size())
            paletteList_->setContent(paletteContent());
        if (const auto current = formTabs_->current(); current && pageAt(*current).id == callbacks_.activeForm()) {
            pageAt(*current).selection = selection_;
            pageAt(*current).shownTabs = shownTabs_;
        }
        refreshPage();
    }
private:
    void updateTheme() {
        if (!canvasHost_) return;
        const auto next = std::pair{form_.colors.value_or(app_.colorScheme()), form_.style.value_or(app_.style())};
        if (next == appliedTheme_) return;
        appliedTheme_ = next;
        auto theme = std::make_shared<glw::Theme>(glw::Theme::of(next.first, next.second));
        // The document tabs and their backing panel are a single surface. Keep the
        // actual controls and inner docks in the unmodified form theme.
        if (formTabs_) {
            auto tabs = std::make_shared<glw::Theme>(*theme);
            tabs->dock.tabsJoined = true;
            tabs->dock.selectedTab = tabs->dock.background;
            formTabs_->setThemeOverride(std::move(tabs));
        }
        canvasHost_->setThemeOverride(std::move(theme));
    }
    void onStyleChanged() override {
        DockArea::onStyleChanged();
        updateTheme();
    }
    std::optional<std::pair<glw::ColorScheme, glw::ThemeStyle>> appliedTheme_;
    FormPage& pageAt(size_t i) const { return static_cast<FormPage&>(*formTabs_->content(i)); }

    void defer(std::function<void()> fn) {
        app_.post([this, alive = std::weak_ptr<int>(alive_), fn = std::move(fn)] {
            if (alive.expired()) return;
            try { fn(); }
            catch (const std::exception& e) { error(*this, e.what()); }
        });
    }

    void showForm(const std::string& id) {
        syncingTabs_ = true;
        const auto& forms = callbacks_.project->forms;
        for (size_t i = formTabs_->count(); i > 0; --i) {
            const auto& key = pageAt(i - 1).id;
            if (!forms.contains(key)) formTabs_->removeTab(i - 1);
            else formTabs_->setTitle(i - 1, glw::LocalizedText(forms.at(key).logic.name));
        }
        size_t i = 0;
        while (i < formTabs_->count() && pageAt(i).id != id) ++i;
        if (i == formTabs_->count())
            formTabs_->addTab(glw::LocalizedText(forms.at(id).logic.name), std::make_unique<FormPage>(id));
        else formTabs_->setCurrent(i);
        formTabs_->setClosable(formTabs_->count() > 1);
        auto& current = pageAt(i);
        if (canvasHost_ != current.content()) appliedTheme_.reset();
        canvasHost_ = current.content();
        selection_ = current.selection;
        shownTabs_ = current.shownTabs;
        syncingTabs_ = false;
    }

    void activatePage(const std::string& id, ProjectEdit edit = {}) {
        const auto previous = callbacks_.activeForm();
        if (!edit && (previous == id || !callbacks_.project->forms.contains(id))) return;
        for (size_t i = 0; i < formTabs_->count(); ++i) {
            auto& page = pageAt(i);
            if (page.id != previous) continue;
            page.selection = selection_;
            page.shownTabs = shownTabs_;
        }
        if (edit) callbacks_.editProject(std::move(edit));
        else callbacks_.activateForm(id);
        refreshPage();
    }

    void refreshPage() {
        // Inactive pages keep selection and scroll, never edit callbacks into another form.
        while (!canvasHost_->children().empty()) canvasHost_->removeChild(*canvasHost_->children().back());
        showForm(callbacks_.activeForm());
        refreshProject();
        refreshStructure();
        select(form_.find(selection_) || actionRows_.contains(selection_) ? selection_ : std::string{});
    }

    void openForm(std::string id) { defer([this, id] { activatePage(id); }); }
    void editProject(ProjectEdit edit) { defer([this, edit = std::move(edit)] { activatePage({}, edit); }); }

    void nameForm(std::string id, bool duplicate = false) {
        const auto& project = *callbacks_.project;
        const auto title = id.empty() ? tr("New Form") : duplicate ? tr("Duplicate Form") : tr("Rename Form");
        std::string text = id.empty() ? project.uniqueName("Form") : project.forms.at(id).logic.name;
        if (duplicate) text = project.uniqueName(text);
        auto name = std::make_shared<std::string>(text);
        auto field = std::make_unique<glw::LineEdit>();
        field->setText(text);
        field->selectAll();
        field->setOnChanged([name](const auto& value) { *name = value; });
        glw::showDialog(*this, {.title = title, .content = std::move(field), .buttons = {tr("Apply"), tr("Cancel")},
            .onClosed = [this, alive = std::weak_ptr<int>(alive_), name, id, duplicate](auto choice) {
                if (alive.expired() || choice != 0u) return;
                editProject([=](FormProject& project, std::string& active) {
                    if (name->find_first_not_of(" \t\r\n") == name->npos) throw std::runtime_error("Enter a form name.");
                    if (id.empty() || duplicate) {
                        if (project.uniqueName(*name) != *name) throw std::runtime_error("This form name is in use.");
                        Form form = duplicate ? project.forms.at(id) : Form::blank();
                        form.logic.name = *name;
                        active = project.add(std::move(form));
                    } else project.forms.at(id).logic.name = *name;
                });
            }});
    }

    void transferForm(const std::string& id = {}) {
        const bool importing = id.empty();
        using Kind = glw::platform::FileDialogKind;
        app_.showFileDialog({.kind = importing ? Kind::Open : Kind::Save,
            .title = translate(importing ? tr("Import Form") : tr("Export Form")),
            .location = importing ? "" : callbacks_.project->forms.at(id).logic.name + ".flowui",
            .filters = {{"FlowGUI", "flowui"}}},
            [this, alive = std::weak_ptr<int>(alive_), id](glw::platform::FileDialogResult result) {
                if (alive.expired()) return;
                if (result.failed()) { error(*this, result.error); return; }
                if (result.files.empty()) return;
                const auto& path = result.files.front();
                if (id.empty()) {
                    editProject([path](FormProject& project, std::string& active) {
                        active = project.import(FormProject::load(path, standardControls()));
                    });
                } else defer([this, id, path] {
                    callbacks_.exportForm(id, fg::file::path(path).extension().empty() ? path + ".flowui" : path);
                });
            }, root() ? dynamic_cast<glw::Window*>(root()->host()) : nullptr);
    }

    void formMenu(glw::Widget& row, glw::Point pos, const std::string& id) {
        std::vector<glw::MenuItem> items;
        const auto command = [&](glw::LocalizedText title, std::function<void()> run) {
            items.push_back({.text = std::move(title), .onTriggered = [this, alive = std::weak_ptr<int>(alive_), run] {
                if (!alive.expired()) defer(run);
            }});
        };
        command(tr("Open"), [this, id] { openForm(id); });
        command(tr("Set as Startup Form"), [this, id] {
            editProject([id](FormProject& project, std::string&) { project.startup = id; });
        });
        items.back().enabled = id != callbacks_.project->startup;
        items.push_back(glw::MenuItem::separatorItem());
        command(tr("Rename Form"), [this, id] { nameForm(id); });
        command(tr("Duplicate Form"), [this, id] { nameForm(id, true); });
        command(tr("Export Form"), [this, id] { transferForm(id); });
        command(tr("Delete Form"), [this, id] {
            glw::showMessage(*this, tr("Delete Form"), glw::LocalizedText(callbacks_.project->forms.at(id).logic.name),
                {tr("Delete"), tr("Cancel")}, [this, id, alive = std::weak_ptr<int>(alive_)](auto choice) {
                    if (alive.expired() || choice != 0u) return;
                    editProject([id](FormProject& project, std::string& active) {
                        project.erase(id);
                        if (active == id) active = project.startup;
                    });
                });
        });
        items.back().enabled = id != callbacks_.project->startup;
        glw::showContextMenu(row, pos, std::move(items));
    }

    void refreshProject() {
        auto column = std::make_unique<glw::Widget>();
        stack(*column);
        auto section = std::make_unique<EditorSection>(EditorSection::Props{
            .title = tr("Forms"), .expanded = formsExpanded_, .onToggled = [this](bool open) { formsExpanded_ = open; }});
        section->setAlignment(glw::Alignment::Stretch, glw::Alignment::Start);
        auto create = std::make_shared<glw::Action>(tr("New Form"), [this] { nameForm({}); });
        create->setIcon(fged::gl::studioIcon("add"));
        section->addAction(std::move(create));
        const auto& project = *callbacks_.project;
        for (const auto& [id, form] : project.forms) {
            auto handle = std::make_unique<DragHandle>(glw::DragData{paletteDrag, "form:" + id}, nullptr);
            handle->setPadding({3, 4, 3, 4});
            handle->clicked = [this, key = id] { openForm(key); };
            auto line = std::make_unique<glw::Widget>();
            stack(*line, glw::Orientation::Horizontal);
            line->add(std::make_unique<PaletteGlyph>(id == project.startup ? Glyph::Overlay : Glyph::Group));
            const auto title = id == project.startup ? "★ " + form.logic.name : form.logic.name;
            auto& label = line->add(std::make_unique<glw::Label>(glw::Label::Props{
                .text = glw::LocalizedText(title), .muted = id != callbacks_.activeForm(), .elide = true}));
            label.setStretch(1);
            handle->add(std::move(line));
            handle->setToolTip(id == project.startup ? tr("Startup form") : tr("Drag to the layout"));
            handle->contextMenu = [this, key = id](auto& row, auto pos) { formMenu(row, pos, key); };
            section->addContent(std::move(handle));
        }
        column->add(std::move(section));
        auto group = std::make_unique<EditorSection>(EditorSection::Props{
            .title = tr("Actions"), .expanded = actionsExpanded_, .onToggled = [this](bool open) { actionsExpanded_ = open; }});
        group->setAlignment(glw::Alignment::Stretch, glw::Alignment::Start);
        auto add = std::make_shared<glw::Action>(tr("Add action"), [this] { addAction(); });
        add->setIcon(fged::gl::studioIcon("add"));
        group->addAction(std::move(add));
        actionRows_.clear();
        for (const auto& def : project.actions) {
            auto action = std::make_shared<glw::Action>(glw::LocalizedText(def.settings["text"].asString(def.id)),
                [this, key = def.key()] { defer([this, key] { select(key); }); });
            auto icon = resourceIcon(def.settings["icon"]);
            action->setIcon(icon.empty() ? glw::Icon::fromSvg(
                R"(<svg viewBox="0 0 20 20"><path fill="#ebac47" d="M11 1 3 12h6l-1 7 9-12h-6l2-6z"/></svg>)") : std::move(icon));
            action->setToolTip(glw::LocalizedText(def.displayName() + "  " + def.settings["shortcut"].asString()));
            action->setChecked(def.key() == selection_);
            actionRows_.emplace(def.key(), action);
            group->addContent(std::make_unique<ActionRow>(std::move(action), [this, id = def.id, alive = std::weak_ptr<int>(alive_)] {
                if (!alive.expired()) removeAction(id);
            }));
        }
        column->add(std::move(group));
        projectPanel_->setContent(std::move(column));
    }

    static std::unique_ptr<glw::Widget> searchable(std::unique_ptr<glw::Widget> view,
            std::function<void(const std::string&)> changed) {
        auto panel = std::make_unique<glw::Widget>();
        panel->setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical, 0.0f));
        auto& search = panel->add(std::make_unique<glw::SearchField>(glw::SearchField::Props{.onChanged = std::move(changed)}));
        search.setMargin({7, 7, 7, 3});
        view->setStretch(1);
        panel->add(std::move(view));
        return panel;
    }

    void filterPanel(glw::ScrollArea& panel, const std::string& text) {
        const auto key = searchKey(text);
        const auto matches = [&](const glw::LocalizedText& label) {
            return key.empty() || searchKey(label.source).find(key) != std::string::npos ||
                searchKey(translate(label)).find(key) != std::string::npos;
        };
        const auto contains = [&](auto&& self, const glw::Widget& item) -> bool {
            if (const auto* label = dynamic_cast<const glw::Label*>(&item)) return matches(label->text());
            if (const auto* button = dynamic_cast<const glw::Button*>(&item)) return matches(button->text());
            if (const auto* row = dynamic_cast<const DragHandle*>(&item)) {
                if (row->key() == "LineEdit" && matches(tr("Search Field"))) return true;
                if (row->key() == "tabs" && matches(tr("Stacked Widget"))) return true;
            }
            for (const auto& child : item.children()) if (self(self, *child)) return true;
            return false;
        };
        const auto filter = [&](auto&& self, glw::Widget& item, bool all) -> bool {
            if (auto* section = dynamic_cast<EditorSection*>(&item)) {
                const bool entire = all || matches(section->heading());
                bool any = entire;
                for (const auto& child : section->content().children()) any |= self(self, *child, entire);
                section->showMatches(!key.empty(), any);
                return any;
            }
            if (auto* grid = dynamic_cast<PropertyGrid*>(&item))
                return grid->filter([&](const auto& cell) { return all || contains(contains, cell); });
            const bool show = all || contains(contains, item);
            item.setVisible(show);
            return show;
        };
        if (auto* body = panel.content()) {
            for (const auto& child : body->children()) filter(filter, *child, key.empty());
            panel.setOffset({});
        }
    }

    ToolPanelScroll* paletteList_ = nullptr;
    std::size_t pluginCount_ = 0;
    std::unique_ptr<glw::Widget> makePalette() {
        auto scroll = std::make_unique<ToolPanelScroll>();
        paletteList_ = scroll.get();
        scroll->setContent(paletteContent());
        return searchable(std::move(scroll), [this](const auto& text) { filterPanel(*paletteList_, text); });
    }

    std::unique_ptr<glw::Widget> paletteContent() {
        pluginCount_ = callbacks_.pluginForms ? callbacks_.pluginForms->files().size() : 0;
        auto palette = std::make_unique<glw::Widget>();
        palette->setPadding(glw::Insets::all(6));
        stack(*palette);
        const auto category = [&](glw::LocalizedText name) -> EditorSection& {
            return palette->add(std::make_unique<EditorSection>(EditorSection::Props{.title = std::move(name), .expanded = true}));
        };
        auto& layouts = category(tr("Layouts"));
        auto& containers = category(tr("Containers"));
        auto& controls = category(tr("Controls"));
        auto& inputs = category(tr("Input fields"));
        auto& views = category(tr("Data views"));
        auto& desktop = category(tr("Menus and bars"));
        auto& charts = category(tr("Charts"));
        auto& indicators = category(tr("Indicators"));
        if (callbacks_.pluginForms && !callbacks_.pluginForms->files().empty()) {
            auto& providers = palette->add(std::make_unique<EditorSection>(EditorSection::Props{.title = tr("Plugin controls"), .expanded = true}));
            for (const auto& [name, path] : callbacks_.pluginForms->files()) {
                auto label = name.substr(7, name.size() - 7 - std::string_view(".flowui").size());
                addPaletteItem(providers, {paletteDrag, name}, glw::LocalizedText(label), Glyph::Group);
            }
        }
        struct Entry { const char* type; EditorSection& section; glw::LocalizedText title; Glyph icon; };
        const Entry entries[]{
            {"Button", controls, tr("Button"), Glyph::Button}, {"Label", controls, tr("Label"), Glyph::Label},
            {"Image", controls, tr("Image View"), Glyph::Image}, {"Canvas", controls, tr("Canvas"), Glyph::Grid},
            {"LineEdit", inputs, tr("Line Edit"), Glyph::LineEdit}, {"TextEdit", inputs, tr("Text Edit"), Glyph::TextEdit},
            {"CheckBox", inputs, tr("Check Box"), Glyph::CheckBox}, {"RadioButton", inputs, tr("Radio Button"), Glyph::RadioButton},
            {"ComboBox", inputs, tr("Combo Box"), Glyph::ComboBox}, {"SpinBox", inputs, tr("Spin Box"), Glyph::SpinBox},
            {"Slider", inputs, tr("Slider"), Glyph::Slider}, {"DateEdit", inputs, tr("Date Edit"), Glyph::Date},
            {"TimeEdit", inputs, tr("Time Edit"), Glyph::Time}, {"ColorPicker", inputs, tr("Color Picker"), Glyph::Color},
            {"ListView", views, tr("List View"), Glyph::List}, {"TreeView", views, tr("Tree View"), Glyph::Tree},
            {"TableView", views, tr("Table View"), Glyph::Table},
            {"MenuBar", desktop, tr("Menu Bar"), Glyph::MenuBar}, {"ToolBar", desktop, tr("Toolbar"), Glyph::MenuBar},
            {"StatusBar", desktop, tr("Status Bar"), Glyph::Status},
            {"LineChart", charts, tr("Line Chart"), Glyph::LineChart}, {"BarChart", charts, tr("Bar Chart"), Glyph::BarChart},
            {"PieChart", charts, tr("Pie Chart"), Glyph::PieChart}, {"TreeMap", charts, tr("TreeMap"), Glyph::TreeMap},
            {"ScatterChart", charts, tr("Scatter Chart"), Glyph::Scatter}, {"HeatMap", charts, tr("Heat Map"), Glyph::HeatMap},
            {"Histogram", charts, tr("Histogram"), Glyph::Histogram},
            {"ProgressBar", indicators, tr("Progress Bar"), Glyph::ProgressBar}, {"Gauge", indicators, tr("Gauge"), Glyph::Gauge},
            {"Sparkline", indicators, tr("Sparkline"), Glyph::Spark},
        };
        for (const auto& entry : entries)
            if (std::ranges::find(catalog_, entry.type, &ControlType::type) != catalog_.end())
                addPaletteItem(entry.section, {paletteDrag, entry.type}, entry.title, entry.icon);
        for (const auto& type : catalog_) {
            if (type.type != "UserControl" && type.type != "Spacer" && type.type != "Separator" && std::ranges::find(entries, type.type, &Entry::type) == std::end(entries))
                addPaletteItem(controls, {paletteDrag, type.type}, tr(type.type), Glyph::Control);
        }
        for (const auto& choice : layoutChoices) {
            const auto glyph = choice.value == LayoutKind::Grid ? Glyph::Grid :
                choice.value == LayoutKind::Horizontal ? Glyph::Horizontal :
                choice.value == LayoutKind::Overlay ? Glyph::Overlay : Glyph::Vertical;
            addPaletteItem(layouts, {layoutDrag, choice.key}, tr(choice.label), glyph);
        }
        addPaletteItem(containers, {dockDrag, {}}, tr("Dock Widget"), Glyph::Dock);
        addPaletteItem(layouts, {layoutDrag, "splitter"}, tr("Splitter"), Glyph::Splitter);
        addPaletteItem(containers, {layoutDrag, "group"}, tr("Group Box"), Glyph::Group);
        addPaletteItem(containers, {layoutDrag, "tabs"}, tr("Tab View"), Glyph::Tabs);
        addPaletteItem(containers, {layoutDrag, "panel"}, tr("Collapsible Panel"), Glyph::Panel);
        addPaletteItem(containers, {layoutDrag, "scroll"}, tr("Scroll Area"), Glyph::Scroll);
        addPaletteItem(layouts, {paletteDrag, "Spacer"}, tr("Spacer"), Glyph::Spacer);
        addPaletteItem(layouts, {paletteDrag, "Separator"}, tr("Separator"), Glyph::Separator);
        return palette;
    }

    static void addPaletteItem(EditorSection& palette, glw::DragData data, glw::LocalizedText label, Glyph glyph) {
        auto item = std::make_unique<DragHandle>(std::move(data), nullptr);
        item->setPadding({6, 3, 6, 3});
        auto row = std::make_unique<glw::Widget>();
        stack(*row, glw::Orientation::Horizontal);
        row->add(std::make_unique<PaletteGlyph>(glyph));
        auto name = std::make_unique<glw::Label>(glw::Label::Props{.text = std::move(label), .elide = true});
        name->setAlignment(glw::Alignment::Stretch, glw::Alignment::Center);
        name->setStretch(1);
        row->add(std::move(name));
        item->add(std::move(row));
        item->setToolTip(tr("Drag to the layout"));
        palette.addContent(std::move(item));
    }

    void postDrop(glw::DragData data, DropLocation where) {
        app_.post([this, alive = std::weak_ptr<int>(alive_), data = std::move(data), where = std::move(where)] {
            if (!alive.expired()) drop(data, where);
        });
    }

    std::unique_ptr<LayoutSurface> makeSurface(const std::string& id) {
        auto surface = std::make_unique<LayoutSurface>(form_, id,
            [this](glw::DragData data, DropLocation where) { postDrop(std::move(data), std::move(where)); },
            [this, id] { canvasSelect(id); }, [this] { requestDelete(); });
        surfaces_[id] = surface.get();
        return surface;
    }

    void canvasSelect(const std::string& id) {
        select(id);
        if (root()) root()->setFocus(canvas_);
    }

    void select(std::string id) {
        const auto owner = callbacks_.activeForm ? callbacks_.activeForm() : std::string{};
        const bool keepPosition = selection_ == id && owner == detailsForm_;
        detailsForm_ = owner;
        if (auto previous = actionRows_.find(selection_); previous != actionRows_.end()) previous->second->setChecked(false);
        selection_ = std::move(id);
        if (auto current = actionRows_.find(selection_); current != actionRows_.end()) current->second->setChecked(true);
        if (const auto view = canvasItems_.find(selection_); view != canvasItems_.end()) {
            for (auto* child = view->second; child->parent(); child = child->parent())
                if (auto* tabs = dynamic_cast<FormTabView*>(child->parent()))
                    if (const auto index = tabs->indexOf(*child)) tabs->setCurrent(*index);
        }
        for (const auto& [key, item] : items_) item->setSelected(key == selection_);
        for (const auto& [key, menu] : menus_) menu->setSelected(key == selection_);
        for (const auto& [key, surface] : surfaces_) surface->setSelected(key == selection_);
        deleteAction_->setEnabled(!selection_.empty());
        inspector_->selectItem(selection_);
        widthEditor_ = heightEditor_ = nullptr;
        details_->replace(details(selection_), keepPosition);
        filterPanel(*details_, detailsQuery_);
    }

    void refreshName(const std::string& id) {
        if (inspectorQuery_.empty()) inspector_->renameItem(*form_.find(id));
        else inspector_->refresh(form_, selection_, inspectorQuery_);
    }

    void requestDelete() {
        if (selection_.empty()) return;
        if (selection_.starts_with("Action.")) {
            removeAction(selection_.substr(7));
            return;
        }
        const auto id = selection_;
        auto candidate = form_;
        const auto* item = form_.find(id);
        const auto removal = candidate.remove(id);
        if (!item || !removal) return;
        const bool bound = callbacks_.hasBindings(*removal);
        const bool containsItems = item->layout() && (!item->layout()->items.empty() || !item->layout()->docks.empty());
        if (!bound && !containsItems) {
            deferDelete(id);
            return;
        }
        const auto info = !bound ? tr("This also removes the items inside the layout.") :
            containsItems ? tr("The items inside the layout will be removed. Their references in Logic will report errors.") :
            tr("References to this item will report errors in Logic.");
        glw::showMessage(*this, tr("Delete {item}?").arg("item", item->displayTitle()), info,
            {tr("Delete"), tr("Cancel")}, [this, alive = std::weak_ptr<int>(alive_), id](auto choice) {
                if (!alive.expired() && choice == 0u) deferDelete(id);
            });
    }

    void deferDelete(const std::string& id) {
        app_.post([this, alive = std::weak_ptr<int>(alive_), id] {
            if (alive.expired()) return;
            auto changed = form_;
            const auto removal = changed.remove(id);
            if (!removal) return;
            try {
                callbacks_.remove(std::move(changed), *removal);
                refreshStructure();
                canvasSelect(removal->parent);
            } catch (const std::exception& e) {
                error(*this, e.what());
            }
        });
    }

    template<class T, size_t N, class Set>
    static void choiceField(PropertyGrid& body, glw::LocalizedText label, T value,
                            const std::array<FormChoice<T>, N>& choices, Set set) {
        std::vector<glw::LocalizedText> labels;
        for (const auto& choice : choices) labels.push_back(tr(choice.label));
        const auto current = std::ranges::find(choices, value, &FormChoice<T>::value) - choices.begin();
        body.addRow(std::move(label), std::make_unique<glw::ComboBox>(glw::ComboBox::Props{
            .items = std::move(labels), .current = static_cast<size_t>(current),
            .onChanged = [choices, set = std::move(set)](size_t index) { set(choices[index].value); }
        }));
    }

    EditorSection& section(glw::Widget& body, const char* name, bool initiallyOpen = true) {
        const bool expanded = sectionOpen_.try_emplace(name, initiallyOpen).first->second;
        return body.add(std::make_unique<EditorSection>(EditorSection::Props{
            .title = tr(name), .expanded = expanded, .onToggled = [this, name](bool open) { sectionOpen_[name] = open; }
        }));
    }

    PropertyGrid& propertySection(glw::Widget& body, const char* name) {
        return section(body, name).addContent(std::make_unique<PropertyGrid>());
    }

    void layoutFields(glw::Widget& sections, const std::string& id, const FormLayout& layout) {
        if (hasPages(layout.kind)) {
            tabFields(sections, id, layout);
            return;
        }
        auto& body = propertySection(sections, "Layout");
        choiceField(body, tr("Layout type"), layout.kind, layoutChoices, [this, id](LayoutKind kind) {
            auto changed = form_;
            changed.layout(id)->setKind(kind);
            if (!save(std::move(changed))) return;
            // A menu callback is still using the old ComboBox.
            app_.post([this, alive = std::weak_ptr<int>(alive_), id] {
                if (alive.expired()) return;
                refreshStructure();
                if (selection_ == id) select(id);
            });
        });
        if (layout.kind != LayoutKind::Overlay) body.addRow(tr("Spacing"), std::make_unique<glw::SpinBox>(glw::SpinBox::Props{
            .value = layout.spacing, .minimum = 0, .maximum = FormLayout::maxMargin, .decimals = 1,
            .onChanged = [this, id](double value) {
                auto changed = form_;
                changed.layout(id)->spacing = static_cast<float>(value);
                if (save(std::move(changed))) refreshLater();
            }
        }));
        if (layout.kind == LayoutKind::Grid) {
            gridCounts(body, id, layout);
            trackFields(sections, id, layout, true);
            trackFields(sections, id, layout, false);
        } else if (layout.kind != LayoutKind::Overlay) {
            choiceField(body, tr("Group alignment"), layout.stackAlignment, stackAlignments, [this, id](glw::Alignment value) {
                auto changed = form_;
                changed.layout(id)->stackAlignment = value;
                if (save(std::move(changed))) refreshLater();
            });
        }
        marginFields(propertySection(sections, "Margins"), id, layout.margins);
        if (layout.scroll) {
            auto& bars = propertySection(sections, "Scrollbars");
            const auto addPolicy = [&](const char* title, glw::ScrollBarPolicy ScrollSettings::* policy) {
                choiceField(bars, tr(title), (*layout.scroll).*policy, scrollPolicies, [this, id, policy](glw::ScrollBarPolicy value) {
                    auto changed = form_;
                    (*changed.layout(id)->scroll).*policy = value;
                    if (save(std::move(changed))) refreshLater();
                });
            };
            addPolicy("Horizontal scrollbar", &ScrollSettings::horizontal);
            addPolicy("Vertical scrollbar", &ScrollSettings::vertical);
        }
    }

    std::string addTabPage(Form& form, const std::string& id) const {
        const auto* layout = form.layout(id);
        if (!layout) return {};
        std::size_t suffix = 1;
        std::string key;
        const bool split = layout->kind == LayoutKind::Splitter;
        do { key = id + (split ? "_Pane" : "_Page") + std::to_string(suffix++); } while (form.find(key) || callbacks_.isIdReserved(key));
        FormItem page{.id = key, .title = translate((split ? tr("Pane {number}") : tr("Page {number}")).arg("number", std::to_string(suffix - 1))),
                      .content = FormLayout{.kind = LayoutKind::Vertical}};
        return form.add(std::move(page), {.container = id, .index = layout->items.size()}) ? key : std::string{};
    }

    void tabFields(glw::Widget& body, const std::string& id, const FormLayout& layout) {
        const bool split = layout.kind == LayoutKind::Splitter;
        const bool stacked = !layout.showTabs;
        auto& pages = section(body, split ? "Panes" : "Pages");
        auto add = std::make_shared<glw::Action>(split ? tr("Add pane") : stacked ? tr("Add page") : tr("Add tab"), [this, id] {
            auto changed = form_;
            const auto page = addTabPage(changed, id);
            if (page.empty() || !save(std::move(changed))) return;
            callbacks_.itemAdded(*form_.find(page));
            shownTabs_[id] = page;
            app_.post([this, id, alive = std::weak_ptr<int>(alive_)] {
                if (alive.expired()) return;
                refreshStructure();
                if (selection_ == id) select(id);
            });
        });
        add->setIcon(fged::gl::studioIcon("add"));
        pages.addAction(std::move(add));
        if (split) {
            auto& fields = pages.addContent(std::make_unique<PropertyGrid>());
            fields.addRow(tr("Orientation"), std::make_unique<glw::ComboBox>(glw::ComboBox::Props{
                .items = {tr("Horizontal"), tr("Vertical")}, .current = layout.splitVertically ? 1u : 0u,
                .onChanged = [this, id](std::size_t index) {
                    auto changed = form_;
                    changed.layout(id)->splitVertically = index == 1;
                    if (save(std::move(changed))) refreshLater();
                }}));
            for (const auto& pane : layout.items) {
                fields.addRow(glw::LocalizedText(pane.title), std::make_unique<glw::SpinBox>(glw::SpinBox::Props{
                    .value = pane.placement.stretch > 0 ? pane.placement.stretch : 1.0, .minimum = 0.01, .maximum = maxLayoutWeight,
                    .decimals = 2, .onChanged = [this, key = pane.id](double weight) {
                        auto changed = form_;
                        changed.find(key)->placement.stretch = static_cast<float>(weight);
                        if (save(std::move(changed))) refreshLater();
                    }}));
            }
            eventField(propertySection(body, "Events"), id, "Resized");
            return;
        }
        auto& fields = pages.addContent(std::make_unique<PropertyGrid>());
        fields.addRow(tr("Show tabs"), std::make_unique<glw::CheckBox>(glw::CheckBox::Props{
            .checked = layout.showTabs, .onToggled = [this, id](bool value) {
                auto changed = form_;
                changed.layout(id)->showTabs = value;
                if (save(std::move(changed), "events:tabs:" + id)) refreshItemDetails(id);
            }}));
        if (!layout.items.empty()) {
            std::vector<glw::LocalizedText> labels;
            std::vector<std::string> keys;
            std::size_t current = 0;
            for (const auto& page : layout.items) {
                if (page.id == layout.initialTab) current = keys.size();
                keys.push_back(page.id);
                labels.emplace_back(page.title);
            }
            fields.addRow(stacked ? tr("Initial page") : tr("Initial tab"), std::make_unique<glw::ComboBox>(glw::ComboBox::Props{
                .items = std::move(labels), .current = current,
                .onChanged = [this, id, keys = std::move(keys)](std::size_t index) {
                    auto changed = form_;
                    changed.layout(id)->initialTab = keys[index];
                    save(std::move(changed));
                }
            }));
            for (const auto& page : layout.items)
                fields.addRow(glw::LocalizedText(page.title), std::make_unique<glw::Button>(tr("Edit page"), [this, key = page.id] {
                    app_.post([this, key, alive = std::weak_ptr<int>(alive_)] { if (!alive.expired()) select(key); });
                }));
        }
        if (!stacked) eventField(propertySection(body, "Events"), id, "Active Tab Changed");
    }

    void gridCounts(PropertyGrid& body, const std::string& id, const FormLayout& layout) {
        const auto counts = [&](glw::LocalizedText label, int FormLayout::*dimension, int Cell::*coordinate, int Placement::*span,
                                std::vector<float> FormLayout::*weights, std::vector<float> FormLayout::*sizes) {
            int occupied = 1;
            for (const auto& item : layout.items) occupied = std::max(occupied, item.cell.*coordinate + item.placement.*span);
            body.addRow(std::move(label), std::make_unique<glw::SpinBox>(glw::SpinBox::Props{
                .value = double(layout.*dimension), .minimum = double(occupied), .maximum = Form::maxTracks,
                .onChanged = [this, id, dimension, weights, sizes](double count) {
                    auto changed = form_;
                    auto& edited = *changed.layout(id);
                    edited.*dimension = static_cast<int>(count);
                    auto& configured = edited.*weights;
                    if (configured.size() > static_cast<std::size_t>(count)) configured.resize(static_cast<std::size_t>(count));
                    auto& lengths = edited.*sizes;
                    if (lengths.size() > static_cast<std::size_t>(count)) lengths.resize(static_cast<std::size_t>(count));
                    if (!save(std::move(changed))) return;
                    app_.post([this, alive = std::weak_ptr<int>(alive_), id] {
                        if (alive.expired()) return;
                        refresh();
                        if (selection_ == id) select(id);
                    });
                }
            }));
        };
        counts(tr("Rows"), &FormLayout::rows, &Cell::row, &Placement::rowSpan, &FormLayout::rowWeights, &FormLayout::rowSizes);
        counts(tr("Columns"), &FormLayout::columns, &Cell::column, &Placement::columnSpan, &FormLayout::columnWeights, &FormLayout::columnSizes);
    }

    struct SizingEditor {
        std::unique_ptr<glw::ComboBox> mode;
        std::unique_ptr<glw::SpinBox> weight;
    };

    static SizingEditor sizingEditor(float initial, std::function<void(float)> apply, float fixed = -1,
                                     std::function<void(float)> applyFixed = {}) {
        auto fixedMode = std::make_shared<bool>(fixed >= 0);
        auto amount = std::make_unique<glw::SpinBox>(glw::SpinBox::Props{
            .value = fixed >= 0 ? double(fixed) : initial > 0 ? double(initial) : 1.0,
            .minimum = fixed >= 0 ? 0.0 : 0.1, .maximum = double(fixed >= 0 ? FormLayout::maxMargin : maxLayoutWeight),
            .step = fixed >= 0 ? 1.0 : 0.1, .decimals = 1, .onChanged = [apply, applyFixed, fixedMode](double value) {
                (*fixedMode ? applyFixed : apply)(static_cast<float>(value));
            }
        });
        auto* amountField = amount.get();
        amount->setEnabled(initial > 0 || fixed >= 0);
        std::vector<glw::LocalizedText> modes{tr("Automatic"), tr("Fit to Content"), tr("Weighted")};
        if (applyFixed) modes.push_back(tr("Fixed"));
        auto sizing = std::make_unique<glw::ComboBox>(glw::ComboBox::Props{
            .items = std::move(modes),
            .current = fixed >= 0 ? std::size_t{3} : initial == automaticWeight ? std::size_t{0} : initial == 0 ? std::size_t{1} : std::size_t{2},
            .onChanged = [amountField, apply, applyFixed, fixedMode, initial, fixed](std::size_t selected) {
                const bool previous = std::exchange(*fixedMode, selected == 3);
                amountField->setEnabled(selected >= 2);
                if (*fixedMode) {
                    amountField->setRange(0, FormLayout::maxMargin);
                    amountField->setStep(1);
                    amountField->setValue(fixed >= 0 ? fixed : 80);
                    applyFixed(static_cast<float>(amountField->value()));
                    return;
                }
                if (previous) {
                    amountField->setRange(0.1, maxLayoutWeight);
                    amountField->setStep(0.1);
                    amountField->setValue(initial > 0 ? initial : 1);
                }
                apply(selected == 0 ? automaticWeight : selected == 1 ? 0.0f : static_cast<float>(amountField->value()));
            }
        });
        return {std::move(sizing), std::move(amount)};
    }

    void trackFields(glw::Widget& body, const std::string& id, const FormLayout& layout, bool rows) {
        auto table = std::make_unique<PropertyGrid>(
            std::vector<glw::GridColumn>{{.minimum = 28}, {.stretch = 1, .minimum = 105}, {.stretch = 0.4f, .minimum = 74}}, true);
        table->addLabel(glw::LocalizedText("#"), true);
        table->addLabel(tr("Sizing"), true);
        table->addLabel(tr("Weight / size"), true);
        const auto weights = rows ? &FormLayout::rowWeights : &FormLayout::columnWeights;
        const auto sizes = rows ? &FormLayout::rowSizes : &FormLayout::columnSizes;
        const auto dimension = rows ? &FormLayout::rows : &FormLayout::columns;
        for (int index = 0; index < layout.*dimension; ++index) {
            const auto change = [this, id, weights, sizes, dimension, index](float weight, float fixed) {
                auto changed = form_;
                auto* edited = changed.layout(id);
                if (!edited || index >= edited->*dimension) return;
                const auto set = [index](std::vector<float>& values, float value) {
                    if (values.size() <= static_cast<std::size_t>(index)) values.resize(index + 1, automaticWeight);
                    values[index] = value;
                };
                if (fixed < 0) set(edited->*weights, weight);
                set(edited->*sizes, fixed);
                if (save(std::move(changed))) refreshLater();
            };
            auto editor = sizingEditor(trackWeight(layout.*weights, index), [change](float value) { change(value, -1); },
                trackWeight(layout.*sizes, index), [change](float value) { change(automaticWeight, value); });
            table->addLabel(glw::LocalizedText(std::to_string(index + 1)));
            table->addCell(std::move(editor.mode));
            table->addCell(std::move(editor.weight));
        }
        section(body, rows ? "Grid Rows" : "Grid Columns").addContent(std::move(table));
    }

    void marginFields(PropertyGrid& body, const std::string& id, const glw::Insets& margins, bool outer = false) {
        const auto edge = [&](glw::LocalizedText label, float glw::Insets::*side) {
            body.addRow(std::move(label), std::make_unique<glw::SpinBox>(glw::SpinBox::Props{
                .value = margins.*side, .minimum = 0, .maximum = FormLayout::maxMargin, .decimals = 1,
                .onChanged = [this, id, side, outer](double value) {
                    auto changed = form_;
                    auto& insets = outer ? changed.find(id)->placement.margin : changed.layout(id)->margins;
                    insets.*side = static_cast<float>(value);
                    if (save(std::move(changed))) refreshLater();
                }
            }));
        };
        edge(tr("Start margin"), &glw::Insets::start);
        edge(tr("Top margin"), &glw::Insets::top);
        edge(tr("End margin"), &glw::Insets::end);
        edge(tr("Bottom margin"), &glw::Insets::bottom);
    }

    template<class T, size_t N>
    void placementField(PropertyGrid& body, const FormItem& item, glw::LocalizedText label,
                        T Placement::*field, const std::array<FormChoice<T>, N>& choices) {
        choiceField(body, std::move(label), item.placement.*field, choices, [this, id = item.id, field](T value) {
            auto changed = form_;
            changed.find(id)->placement.*field = value;
            if (save(std::move(changed))) refreshLater();
        });
    }

    using MenuPath = std::vector<std::size_t>;

    const std::vector<FormAction>& actions() const {
        return callbacks_.project ? callbacks_.project->actions : form_.actions;
    }

    std::vector<glw::MenuItem> actionChoices(const std::string& bar, const MenuPath& path) {
        std::vector<glw::MenuItem> items;
        const auto use = [this, bar, path, alive = std::weak_ptr<int>(alive_)](std::string action) {
            return [this, bar, path, alive, action] {
                if (!alive.expired()) addMenuRow(bar, path, "action", action);
            };
        };
        for (const auto& action : actions()) {
            items.push_back({.text = glw::LocalizedText(action.settings["text"].asString(action.id)),
                .onTriggered = use(action.id), .shortcut = glw::LocalizedText(action.settings["shortcut"].asString()),
                .icon = resourceIcon(action.settings["icon"])});
        }
        if (!items.empty()) items.push_back(glw::MenuItem::separatorItem());
        items.push_back({.text = tr("Add action"), .onTriggered = use({}), .icon = menuItemIcon("action")});
        return items;
    }

    void addAction(const std::string& bar = {}, MenuPath path = {}) {
        defer([this, bar, path] {
            FormAction action;
            size_t suffix = 1;
            do { action.id = "Action" + std::to_string(suffix++); }
            while (std::ranges::find(actions(), action.id, &FormAction::id) != actions().end() ||
                   callbacks_.isIdReserved(action.key()));
            action.settings.set("text", action.id);
            callbacks_.editProject([&](FormProject& project, std::string& active) {
                project.actions.push_back(action);
                if (!bar.empty()) appendMenuRow(project.forms.at(active), bar, path, "action", action.id);
            });
            actionsExpanded_ = true;
            refreshProject();
            refresh();
            select(action.key());
        });
    }

    void removeAction(const std::string& id) {
        defer([this, id] {
            callbacks_.editProject([&](FormProject& project, std::string&) {
                for (const auto& [key, form] : project.forms)
                    if (form.usesAction(id)) throw std::runtime_error("Action in use by " + form.logic.name + ".");
                const auto key = "Action." + id;
                for (const auto& graph : project.logic.graphs)
                    for (const auto& node : graph.nodes)
                        if (node.def == "hostvar:" + key || node.def == "event:" + key + ".Triggered")
                            throw std::runtime_error("Action in use by " + graph.name + ".");
                std::erase_if(project.actions, [&](const auto& action) { return action.id == id; });
            });
            refreshProject();
            refresh();
            select({});
        });
    }

    void actionFields(glw::Widget& body, const FormAction& action) {
        const auto id = action.id;
        auto& panel = section(body, "Action");
        auto& fields = panel.addContent(std::make_unique<PropertyGrid>());
        const auto update = [this, id](const char* field, fg::Json value) {
            callbacks_.editAction(id, field, std::move(value));
            const auto rebuild = std::string_view(field) == "icon" || std::string_view(field) == "checkable";
            defer([this, key = "Action." + id, rebuild] {
                refreshProject();
                refresh();
                if (rebuild && selection_ == key) select(key);
            });
        };
        const auto field = [&](const ControlType::Property& prop) {
            propertyField(fields, prop, action.settings[prop.key], [update, key = prop.key](fg::Json value) {
                update(key, std::move(value));
            });
        };
        field({"text", "Text", ""});
        resourceField(fields, action.settings["icon"], [update](fg::Json icon) { update("icon", std::move(icon)); });
        auto shortcut = std::make_unique<PropertyEdit>(action.settings["shortcut"].asString(),
            [this, id](const std::string& text) -> std::optional<fg::Json> {
                const auto key = glw::Shortcut::parse(text);
                if (!key) return {};
                if (!key->empty()) {
                    for (const auto& other : actions())
                        if (other.id != id && glw::Shortcut::parse(other.settings["shortcut"].asString()) == key) return {};
                }
                return fg::Json(text);
            }, [update](fg::Json key) { update("shortcut", std::move(key)); }, false);
        shortcut->setPlaceholder(glw::LocalizedText("Ctrl+S"));
        shortcut->setToolTip(tr("Enter a unique shortcut such as Ctrl+S or F5."));
        fields.addRow(tr("Shortcut"), std::move(shortcut));
        field({"tooltip", "Tooltip", ""});
        field({"visible", "Initially visible", true});
        field({"enabled", "Enabled", true});
        field({"checkable", "Checkable", false});
        if (action.settings["checkable"].asBool()) field({"checked", "Initially checked", false});
        eventField(propertySection(body, "Events"), action.key(), "Triggered");
    }

    void contextFields(glw::Widget& body, const FormItem& item) {
        if (actions().empty()) return;
        auto& fields = section(body, "Context Menu", false).addContent(std::make_unique<PropertyGrid>());
        const auto& entries = item.control()->properties["contextActions"].items();
        for (const auto& action : actions()) {
            const auto key = action.id;
            const bool selected = std::ranges::any_of(entries, [&](const auto& value) { return value.asString() == key; });
            fields.addRow(glw::LocalizedText(action.displayName()), std::make_unique<glw::CheckBox>(glw::CheckBox::Props{
                .checked = selected, .onToggled = [this, key, id = item.id](bool enabled) {
                    auto changed = form_;
                    auto& ids = changed.find(id)->control()->properties["contextActions"];
                    if (!ids.isArray()) ids = fg::Json::array();
                    std::erase_if(ids.items(), [&](const auto& entry) { return entry.asString() == key; });
                    if (enabled) ids.push(key);
                    save(std::move(changed));
                }}));
        }
    }

    void timerFields(glw::Widget& body) {
        auto& timers = section(body, "Timers");
        auto add = std::make_shared<glw::Action>(tr("Add timer"), [this] {
            if (form_.timers.size() >= Form::maxTimers) {
                error(*this, "This form has reached its timer limit.");
                return;
            }
            auto changed = form_;
            FormTimer timer;
            std::size_t suffix = 1;
            do { timer.id = "Timer" + std::to_string(suffix++); }
            while (std::ranges::find(changed.timers, timer.id, &FormTimer::id) != changed.timers.end() ||
                   callbacks_.isIdReserved(timer.key()));
            changed.timers.push_back(std::move(timer));
            if (save(std::move(changed))) refreshItemDetails({});
        });
        add->setIcon(fged::gl::studioIcon("add"));
        timers.addAction(std::move(add));
        for (const auto& timer : form_.timers) {
            const auto key = timer.key();
            const auto id = timer.id;
            const auto expanded = sectionOpen_.try_emplace(key, true).first->second;
            auto& panel = timers.addContent(std::make_unique<EditorSection>(EditorSection::Props{
                .title = glw::LocalizedText(timer.displayName()), .expanded = expanded,
                .onToggled = [this, key](bool open) { sectionOpen_[key] = open; }
            }));
            auto remove = std::make_shared<glw::Action>(tr("Remove timer"), [this, id] {
                auto changed = form_;
                const auto count = std::erase_if(changed.timers, [&](const FormTimer& item) { return item.id == id; });
                if (count && save(std::move(changed))) refreshItemDetails({});
            });
            remove->setIcon(fged::gl::studioIcon("delete"));
            panel.addAction(std::move(remove));
            auto& fields = panel.addContent(std::make_unique<PropertyGrid>());
            const auto update = [this, id](auto field, auto value) {
                auto changed = form_;
                const auto item = std::ranges::find(changed.timers, id, &FormTimer::id);
                if (item == changed.timers.end()) return false;
                (*item).*field = std::move(value);
                return save(std::move(changed), std::is_same_v<decltype(value), std::string> ? "timer-name:" + id : std::string{});
            };
            fields.addRow(tr("Name"), std::make_unique<glw::LineEdit>(glw::LineEdit::Props{
                .text = timer.name, .placeholder = glw::LocalizedText(id),
                .onChanged = [update, id, &panel](const std::string& name) {
                    if (update(&FormTimer::name, name)) panel.setTitle(glw::LocalizedText(name.empty() ? id : name));
                }
            }));
            fields.addRow(tr("Interval (ms)"), std::make_unique<glw::SpinBox>(glw::SpinBox::Props{
                .value = timer.intervalMs, .minimum = FormTimer::minIntervalMs, .maximum = FormTimer::maxIntervalMs,
                .decimals = 3, .onChanged = [update](double value) { update(&FormTimer::intervalMs, value); }
            }));
            fields.addRow(tr("Repeat"), std::make_unique<glw::CheckBox>(glw::CheckBox::Props{
                .checked = timer.repeat, .onToggled = [update](bool value) { update(&FormTimer::repeat, value); }
            }));
            fields.addRow(tr("Start on open"), std::make_unique<glw::CheckBox>(glw::CheckBox::Props{
                .checked = timer.startOnOpen, .onToggled = [update](bool value) { update(&FormTimer::startOnOpen, value); }
            }));
            eventField(fields, key, "Timeout");
        }
    }

    std::unique_ptr<glw::Widget> details(const std::string& id) {
        auto body = std::make_unique<glw::Widget>();
        stack(*body);
        const auto* item = form_.find(id);
        if (!item && id.starts_with("Action.")) {
            const auto action = std::ranges::find(actions(), id, &FormAction::key);
            if (action != actions().end()) actionFields(*body, *action);
            return body;
        }
        if (!item) {
            auto& theme = propertySection(*body, "Form theme");
            choiceField(theme, tr("Colors"), form_.colors, formColors, [this](auto value) {
                auto changed = form_;
                changed.colors = value;
                if (save(std::move(changed))) refreshLater();
            });
            choiceField(theme, tr("Style"), form_.style, formStyles, [this](auto value) {
                auto changed = form_;
                changed.style = value;
                if (save(std::move(changed))) refreshLater();
            });
            auto& window = propertySection(*body, "Window size");
            window.addRow(tr("Fixed size"), std::make_unique<glw::CheckBox>(glw::CheckBox::Props{
                .checked = form_.fixedSize.has_value(), .onToggled = [this](bool fixed) {
                    auto changed = form_;
                    if (fixed) changed.fixedSize = glw::WindowOptions{}.size;
                    else changed.fixedSize.reset();
                    if (save(std::move(changed))) refreshItemDetails({});
                }}));
            if (form_.fixedSize) {
                for (const auto axis : {&glw::Size::width, &glw::Size::height}) {
                    window.addRow(axis == &glw::Size::width ? tr("Width") : tr("Height"),
                        std::make_unique<glw::SpinBox>(glw::SpinBox::Props{
                            .value = (*form_.fixedSize).*axis, .minimum = Form::minWindow.*axis,
                            .maximum = Form::maxWindow.*axis, .decimals = 0,
                            .onChanged = [this, axis](double value) {
                                if (!form_.fixedSize) return;
                                auto changed = form_;
                                (*changed.fixedSize).*axis = static_cast<float>(value);
                                if (save(std::move(changed))) refreshLater();
                            }}));
                }
            }
            layoutFields(*body, {}, form_.root);
            auto& events = propertySection(*body, "Events");
            eventField(events, "Form", "Opened");
            eventField(events, "Form", "Closed");
            eventField(events, "Form", "Message");
            timerFields(*body);
            return body;
        }
        const auto* control = item->control();
        const bool page = hasPages(*form_.parentLayoutKind(id));
        const auto* type = control ? &findControl(catalog_, control->type) : nullptr;
        auto& identity = propertySection(*body, "Identity");
        identity.addRow(tr("ID"), std::make_unique<glw::Label>(glw::Label::Props{.text = glw::LocalizedText(id), .elide = true}));
        if (type) identity.addRow(tr("Name"), std::make_unique<glw::LineEdit>(glw::LineEdit::Props{
            .text = item->name, .placeholder = glw::LocalizedText(item->displayTitle()),
            .onChanged = [this, id](const std::string& name) {
                auto changed = form_;
                changed.find(id)->name = name;
                if (save(std::move(changed), "name:" + id)) refreshName(id);
            }
        }));
        const bool caption = control && (control->type == "Button" || control->type == "Label" || control->type == "CheckBox" ||
                                         control->type == "RadioButton" || control->type == "StatusBar");
        const bool usesTitle = !control || (control->type != "Image" && control->type != "ProgressBar" &&
            control->type != "Canvas" && control->type != "UserControl" && control->type != "Sparkline" && control->type != "DateEdit" && control->type != "TimeEdit" &&
            control->type != "ColorPicker" && control->type != "ToolBar" && control->type != "LineEdit" && control->type != "Slider" && control->type != "Separator" && control->type != "Spacer");
        if (usesTitle) {
            identity.addRow(control && control->type == "StatusBar" ? tr("Idle text") : caption ? tr("Text") : type || item->dock || page || item->layout()->panelExpanded || item->layout()->groupBox ? tr("Title") : tr("Name"),
                            std::make_unique<glw::LineEdit>(glw::LineEdit::Props{
                .text = item->title, .onChanged = [this, id, type](const std::string& title) {
                    auto changed = form_;
                    auto* edited = changed.find(id);
                    if (!edited || title == edited->title) return;
                    edited->title = title;
                    if (!save(std::move(changed), "title:" + id)) return;
                    refreshName(id);
                    if (!type) {
                        if (form_.find(id)->dock || form_.layout(id)->panelExpanded || form_.layout(id)->groupBox || hasPages(*form_.parentLayoutKind(id))) refreshLater();
                        return;
                    }
                    // Menu bars use a separate preview whose labels come from its menu entries.
                    const auto view = items_.find(id);
                    if (view == items_.end()) return;
                    if (type->setTitle) type->setTitle(*view->second->children().front(), title);
                    else refreshLater();
                }
            }));
        }
        if (item->layout() && item->layout()->groupBox)
            identity.addRow(tr("Show title"), std::make_unique<glw::CheckBox>(glw::CheckBox::Props{
                .checked = item->layout()->showTitle, .onToggled = [this, id](bool value) {
                    auto changed = form_;
                    changed.layout(id)->showTitle = value;
                    if (save(std::move(changed))) refreshLater();
                }}));
        if (item->dock) dockFields(*body, *item);
        else if (!page && item != form_.titleBarMenu() && !toolbarSide(*item)) slotFields(section(*body, "Slot"), *item);
        if (!page) propertySection(*body, "Behavior").addRow(tr("Initially visible"), std::make_unique<glw::CheckBox>(glw::CheckBox::Props{
            .checked = item->placement.visible, .onToggled = [this, id](bool value) {
                auto changed = form_;
                changed.find(id)->placement.visible = value;
                save(std::move(changed));
            }
        }));
        if (item->layout() && item->layout()->panelExpanded) {
            identity.addRow(tr("Initially expanded"), std::make_unique<glw::CheckBox>(glw::CheckBox::Props{
                .checked = *item->layout()->panelExpanded, .onToggled = [this, id](bool expanded) {
                    auto changed = form_;
                    changed.layout(id)->panelExpanded = expanded;
                    save(std::move(changed));
                }
            }));
            eventField(propertySection(*body, "Events"), id, "Toggled");
        }
        if (type) {
            if (callbacks_.project && !control->textStyle.empty()) {
                auto resolved = callbacks_.project->styled(*item);
                controlFields(*body, resolved, *resolved.control(), *type);
            } else controlFields(*body, *item, *control, *type);
            if (type->type != "Spacer" && type->type != "Separator" && type->type != "MenuBar") contextFields(*body, *item);
        }
        else layoutFields(*body, id, *item->layout());
        return body;
    }

    void dockFields(glw::Widget& body, const FormItem& item) {
        auto& dock = propertySection(body, "Docking");
        dock.addRow(tr("Hide tab bar"), std::make_unique<glw::CheckBox>(glw::CheckBox::Props{
            .checked = item.dock->tabBarHidden, .onToggled = [this, id = item.id](bool hidden) { setDockTabHidden(id, hidden); }}));
        choiceField(dock, tr("Initial side"), item.dock->side, dockSides, [this, id = item.id](glw::DockSide side) {
            auto changed = form_;
            changed.find(id)->dock->side = side;
            if (save(std::move(changed))) refreshLater();
        });
        dock.addRow(tr("Initial share (%)"), std::make_unique<glw::SpinBox>(glw::SpinBox::Props{
            .value = double(item.dock->share) * 100, .minimum = 5, .maximum = 90,
            .onChanged = [this, id = item.id](double percent) {
                auto changed = form_;
                changed.find(id)->dock->share = static_cast<float>(percent / 100);
                if (save(std::move(changed))) refreshLater();
            }
        }));
        dock.addRow(tr("Closable"), std::make_unique<glw::CheckBox>(glw::CheckBox::Props{
            .checked = item.dock->closable, .onToggled = [this, id = item.id](bool value) {
                auto changed = form_;
                changed.find(id)->dock->closable = value;
                save(std::move(changed));
            }
        }));
    }

    void setDockTabHidden(const std::string& id, bool hidden) {
        auto changed = form_;
        auto* item = changed.find(id);
        if (!item) return;
        if (toolbarSide(*item)) item->control()->properties.set("hideTab", hidden);
        else if (item->dock) item->dock->tabBarHidden = hidden;
        else return;
        if (save(std::move(changed))) refreshItemDetails(id);
    }

    void syncSlot(const Placement& slot) {
        if (widthEditor_) widthEditor_->sync(slot);
        if (heightEditor_) heightEditor_->sync(slot);
    }

    void applySlot(const std::string& id, const Placement& slot) {
        auto changed = form_;
        changed.find(id)->placement = slot;
        save(std::move(changed));
        syncSlot(form_.find(id)->placement);
        // Also discard any pending canvas preview if persistence failed.
        refreshLater();
    }

    void resizeSlot(const std::string& id, glw::Size size, bool commit) {
        if (selection_ != id || !items_.contains(id)) return;
        const auto* item = form_.find(id);
        if (!item) return;
        auto slot = item->placement;
        const auto parent = *form_.parentLayoutKind(id);
        if (size.width > 0) slot.setMode(true, parent, SlotMode::Fixed, size.width);
        if (size.height > 0) slot.setMode(false, parent, SlotMode::Fixed, size.height);
        if (commit) applySlot(id, slot);
        else syncSlot(slot);
    }

    float currentDimension(const std::string& id, bool across) const {
        const auto* frame = items_.at(id);
        const auto size = frame->size();
        return std::max(1.0f, std::round(across ? size.width : size.height));
    }

    void slotAxis(PropertyGrid& grid, PropertyGrid& limits, const FormItem& item, LayoutKind parent, bool across) {
        auto editor = std::make_unique<SlotAxisEditor>(across, parent,
            [this, id = item.id, across, parent](SlotMode mode, std::optional<float> value) {
                auto slot = form_.find(id)->placement;
                const float amount = value ? *value : mode == SlotMode::Fixed ? currentDimension(id, across) : 1.0f;
                slot.setMode(across, parent, mode, amount);
                applySlot(id, slot);
            });
        editor->addLimits(limits, [this, id = item.id, across](bool lower, std::optional<float> value) {
            auto slot = form_.find(id)->placement;
            auto& bounds = across ? slot.widthLimits : slot.heightLimits;
            // Enabling a bound starts at the measured size, without moving the control.
            (lower ? bounds.minimum : bounds.maximum) = value ? *value : bounds.clamp(currentDimension(id, across));
            if (bounds.fixed) bounds.fixed = bounds.clamp(bounds.fixed);
            applySlot(id, slot);
        });
        editor->sync(item.placement);
        (across ? widthEditor_ : heightEditor_) = editor.get();
        grid.addRow(across ? tr("Width") : tr("Height"), std::move(editor));
    }

    void slotFields(EditorSection& panel, const FormItem& item) {
        const auto parent = *form_.parentLayoutKind(item.id);
        auto& body = panel.addContent(std::make_unique<PropertyGrid>());
        auto& align = section(panel.content(), "Alignment", false).addContent(std::make_unique<PropertyGrid>());
        placementField(align, item, tr("Horizontal alignment"), &Placement::horizontal, alignmentChoices);
        placementField(align, item, tr("Vertical alignment"), &Placement::vertical, alignmentChoices);
        auto& limits = section(panel.content(), "Size limits", false).addContent(std::make_unique<PropertyGrid>());
        slotAxis(body, limits, item, parent, true);
        slotAxis(body, limits, item, parent, false);
        if (parent == LayoutKind::Grid) spanFields(body, item);
        auto& outer = section(panel.content(), "Outer margins", false).addContent(std::make_unique<PropertyGrid>());
        marginFields(outer, item.id, item.placement.margin, true);
        auto reset = std::make_shared<glw::Action>(tr("Reset slot"), [this, id = item.id] {
            auto changed = form_;
            auto& slot = changed.find(id)->placement;
            const bool visible = slot.visible;
            slot = {};
            slot.visible = visible;
            if (save(std::move(changed))) refreshItemDetails(id);
        });
        reset->setIcon(fged::gl::studioIcon("undo"));
        reset->setToolTip(tr("Reset slot"));
        panel.addAction(std::move(reset));
    }

    void eventField(PropertyGrid& body, std::string id, const char* event, std::string prefix = {}) {
        body.addRow(tr(event), std::make_unique<glw::Button>(tr("Edit Logic"), [this, id = std::move(id), event = prefix + event] {
            app_.post([this, alive = std::weak_ptr<int>(alive_), id, event] {
                if (!alive.expired()) callbacks_.editEvent(id, event);
            });
        }));
    }

    void embeddedEventFields(glw::Widget& body, const FormItem& slot) {
        if (!callbacks_.embeddedEvents) return;
        const auto& definitions = *callbacks_.embeddedEvents;
        const auto key = formKey(callbacks_.activeForm(), slot.id);
        const auto prefix = key + ".";
        std::vector<std::string> ids;
        std::vector<glw::LocalizedText> labels;
        const auto first = definitions.lower_bound(prefix);
        auto end = first;
        for (; end != definitions.end() && end->first.starts_with(prefix); ++end) {
            const auto& event = end->second;
            if (!ids.empty() && ids.back() == event.control) continue;
            ids.push_back(event.control);
            labels.emplace_back(event.label);
        }
        if (ids.empty()) return;
        auto& fields = propertySection(body, "Control events");
        auto& selected = eventControls_[key];
        if (std::ranges::find(ids, selected) == ids.end()) selected = ids.front();
        const auto current = std::ranges::find(ids, selected) - ids.begin();
        fields.addRow(tr("Control"), std::make_unique<glw::ComboBox>(glw::ComboBox::Props{
            .items = std::move(labels), .current = std::size_t(current),
            .onChanged = [this, key, id = slot.id, ids = std::move(ids)](std::size_t index) {
                eventControls_[key] = ids.at(index);
                defer([this, key, id] {
                    if (selection_ == id && formKey(callbacks_.activeForm(), id) == key) select(id);
                });
            }}));
        for (auto it = first; it != end; ++it) {
            const auto& event = it->second;
            if (event.control == selected) eventField(fields, slot.id, event.event, selected + ".");
        }
    }

    void spanFields(PropertyGrid& body, const FormItem& item) {
        const auto& parent = *form_.parentLayout(item.id);
        const auto add = [&](const char* label, int Placement::*field, int maximum) {
            for (int span = item.placement.*field + 1; span <= maximum; ++span) {
                auto placement = item.placement;
                placement.*field = span;
                if (!parent.canPlace(item.cell, placement.rowSpan, placement.columnSpan, &item)) {
                    maximum = span - 1;
                    break;
                }
            }
            body.addRow(tr(label), std::make_unique<glw::SpinBox>(glw::SpinBox::Props{
                .value = double(item.placement.*field), .minimum = 1, .maximum = double(maximum),
                .onChanged = [this, id = item.id, field](double value) {
                    auto changed = form_;
                    auto& edited = *changed.find(id);
                    edited.placement.*field = static_cast<int>(value);
                    if (!changed.parentLayout(id)->canPlace(edited.cell, edited.placement.rowSpan, edited.placement.columnSpan, &edited)) return;
                    if (save(std::move(changed))) refreshItemDetails(id);
                }
            }));
        };
        add("Row span", &Placement::rowSpan, parent.rows - item.cell.row);
        add("Column span", &Placement::columnSpan, parent.columns - item.cell.column);
    }

    void refreshItemDetails(const std::string& id) { queueRefresh({}, id); }

    static void propertyField(PropertyGrid& body, const ControlType::Property& field, const fg::Json& stored,
                              std::function<void(fg::Json)> apply, bool chartColor = false) {
        const auto& current = stored.isNull() ? field.initial : stored;
        const auto label = tr(field.title);
        if (!field.choices.empty()) {
            std::vector<glw::LocalizedText> choices;
            for (const auto* choice : field.choices) choices.push_back(tr(choice));
            const auto index = std::clamp<std::int64_t>(current.asInt(), 0, static_cast<std::int64_t>(choices.size()) - 1);
            body.addRow(label, std::make_unique<glw::ComboBox>(glw::ComboBox::Props{
                .items = std::move(choices), .current = static_cast<std::size_t>(index),
                .onChanged = [apply](std::size_t choice) { apply(static_cast<std::int64_t>(choice)); }
            }));
        } else if (field.initial.isBool()) {
            body.addRow(label, std::make_unique<glw::CheckBox>(glw::CheckBox::Props{
                .checked = current.asBool(field.initial.asBool()), .onToggled = [apply](bool value) { apply(value); }
            }));
        } else if (field.initial.isNumber()) {
            const bool integral = field.initial.isInt();
            body.addRow(label, std::make_unique<glw::SpinBox>(glw::SpinBox::Props{
                .value = current.asFloat(field.initial.asFloat()), .minimum = field.minimum, .maximum = field.maximum,
                .step = field.step,
                .decimals = integral ? 0 : field.decimals, .onChanged = [apply, integral](double value) {
                    apply(integral ? fg::Json(static_cast<std::int64_t>(value)) : fg::Json(value));
                }
            }));
        } else {
            const bool color = std::string_view(field.key) == "color" || std::string_view(field.key) == "textColor";
            const bool values = std::string_view(field.key) == "values";
            const bool categories = std::string_view(field.key) == "categories";
            auto text = current.asString();
            if ((values || categories) && current.isArray()) {
                text = current.dump(0);
                text = text.substr(1, text.size() - 2);
            }
            const auto parse = [color, values, categories, chartColor](const std::string& input) -> std::optional<fg::Json> {
                if (color && !validColor(input, chartColor)) return {};
                if (!values && !categories) return fg::Json(input);
                fg::Json array;
                try { array = fg::Json::parse("[" + input + "]"); } catch (const std::exception&) { return {}; }
                if (std::ranges::any_of(array.items(), [categories](const fg::Json& value) {
                    return categories ? !value.isString() : !value.isNumber() || !std::isfinite(value.asFloat());
                })) return {};
                return array;
            };
            std::unique_ptr<glw::Widget> row;
            PropertySwatch* swatch = nullptr;
            if (color) {
                row = std::make_unique<glw::Widget>();
                stack(*row, glw::Orientation::Horizontal);
                swatch = &row->add(std::make_unique<PropertySwatch>(text));
                apply = [swatch, commit = std::move(apply)](fg::Json value) {
                    swatch->display(value.asString());
                    commit(std::move(value));
                };
            }
            auto editor = std::make_unique<PropertyEdit>(std::move(text), parse, std::move(apply));
            editor->setPlaceholder(std::string_view(field.key) == "group" ? tr("This layout") :
                color ? glw::LocalizedText("#RRGGBB") :
                values ? glw::LocalizedText("1, 2, 3") : categories ? tr("\"First\", \"Second\"") : glw::LocalizedText{});
            if (color && chartColor)
                editor->setToolTip(tr("Use #RRGGBB or a palette index such as theme:0. Leave empty for automatic color."));
            if (swatch) {
                editor->setStretch(1);
                swatch->setOnChanged([field = editor.get()](glw::Color c) { field->choose(glw::colorHex(c, c.a < 1.f)); });
                row->add(std::move(editor));
                body.addRow(label, std::move(row));
            } else body.addRow(label, std::move(editor));
        }
    }

    void styleField(PropertyGrid& fields, const FormItem& item) {
        const auto id = item.id;
        const auto current = item.control()->textStyle;
        std::vector<std::string> keys{""};
        std::vector<glw::LocalizedText> names{tr("Default")};
        for (const auto& [key, style] : callbacks_.project->textStyles) {
            keys.push_back(key);
            names.emplace_back(key);
        }
        const auto index = std::ranges::find(keys, current) - keys.begin();
        names.push_back(tr("Save as style…"));
        if (!current.empty()) {
            names.push_back(tr("Reset overrides"));
            names.push_back(tr("Update shared style"));
            names.push_back(tr("Detach style"));
        }
        fields.addRow(tr("Text style"), std::make_unique<glw::ComboBox>(glw::ComboBox::Props{
            .items = std::move(names), .current = static_cast<std::size_t>(index) < keys.size() ? static_cast<std::size_t>(index) : 0,
            .onChanged = [this, id, keys, current](std::size_t i) {
                if (i == keys.size()) {
                    auto name = std::make_shared<std::string>();
                    auto field = std::make_unique<glw::LineEdit>();
                    field->setOnChanged([name](const auto& text) { *name = text; });
                    glw::showDialog(*this, {.title = tr("Save as style…"), .content = std::move(field),
                        .buttons = {tr("Apply"), tr("Cancel")},
                        .onClosed = [this, alive = std::weak_ptr<int>(alive_), name, id](auto choice) {
                            if (alive.expired()) return;
                            defer([this, id] { refreshItemDetails(id); });
                            if (choice != 0u) return;
                            editProject([id, name](FormProject& project, std::string& active) {
                                if (name->find_first_not_of(" \t\r\n") == name->npos || project.textStyles.contains(*name))
                                    throw std::runtime_error("Choose a unique, non-empty style name.");
                                auto& target = *project.forms.at(active).find(id);
                                project.textStyles.emplace(*name, project.styled(target).control()->styleSnapshot());
                                target.control()->inheritStyle(*name);
                            });
                        }});
                    return;
                }
                if (i == keys.size() + 2) {
                    editProject([id, current](FormProject& project, std::string& active) {
                        auto& target = *project.forms.at(active).find(id);
                        project.textStyles.at(current) = project.styled(target).control()->styleSnapshot();
                        target.control()->inheritStyle(current);
                    });
                    return;
                }
                auto changed = form_;
                auto& target = *changed.find(id);
                if (i == keys.size() + 3) {
                    target = callbacks_.project->styled(target);
                    target.control()->textStyle.clear();
                } else target.control()->inheritStyle(i < keys.size() ? keys[i] : current);
                save(std::move(changed));
                defer([this, id] { refreshControl(id, true); });
            }}));
    }

    void fontField(PropertyGrid& fields, const FormItem& item) {
        if (callbacks_.project) styleField(fields, item);
        const auto font = controlFont(item.control()->properties);
        const auto data = item.control()->fontData;
        const auto apply = [this, id = item.id, alive = std::weak_ptr<int>(alive_)](const fg::Font& value, FormFonts::Data file) {
            if (alive.expired() || !context()) return;
            if (file) {
                try {
                    auto spec = fontSpec(value);
                    spec.data = file;
                    context()->fonts.resolve(spec);
                } catch (const std::exception& e) {
                    error(*this, e.what());
                    return;
                }
            }
            auto changed = form_;
            auto* target = changed.find(id);
            if (!target || !target->control()) return;
            if (target->control()->textStyle.empty() && controlFont(target->control()->properties) == value && file == target->control()->fontData) return;
            storeControlFont(target->control()->properties, value);
            if (!target->control()->textStyle.empty() && value == fg::Font{})
                target->control()->properties.set("fontSize", 0.);
            target->control()->fontData = std::move(file);
            if (save(std::move(changed))) refreshControl(id, true);
        };
        auto row = std::make_unique<glw::Widget>();
        stack(*row, glw::Orientation::Horizontal);
        fg::Font sizeOnly;
        sizeOnly.size = font.size;
        auto caption = font.size ? sizeOnly.text() : translate(tr("Default"));
        if (font.bold) caption += " · " + translate(tr("Bold"));
        if (font.italic) caption += " · " + translate(tr("Italic"));
        if (data) caption = font.file + " · " + caption;
        auto button = std::make_unique<glw::Button>(glw::LocalizedText("Aa   " + caption), [this, font, data, apply] {
            fged::gl::showFontPicker(*this, font, [apply, data, name = font.file](const fg::Font& edited) {
                apply(edited, edited.file == name ? data : nullptr);
            }, maximumControlFontSize, data);
        });
        auto preview = fontSpec(font);
        preview.data = data;
        preview.size = 0; // A large document font must not enlarge the property grid.
        button->label().setFontOverride(preview);
        button->label().setElide(true);
        button->setStretch(1);
        button->setToolTip(font == fg::Font{} ? tr("Font") : glw::LocalizedText(font.text()));
        row->add(std::move(button));
        const auto title = tr("Embed font in form");
        auto embed = std::make_shared<glw::Action>(title, [this, title, apply, font] {
            app_.showFileDialog({.kind = glw::platform::FileDialogKind::Open, .title = translate(title),
                .filters = {{"TrueType / OpenType", "ttf;otf;ttc;otc"}}},
                [this, alive = std::weak_ptr<int>(alive_), apply, font](glw::platform::FileDialogResult result) {
                    if (alive.expired() || !context()) return;
                    if (result.failed()) { error(*this, result.error); return; }
                    if (result.files.empty()) return;
                    const auto path = fg::file::path(result.files.front());
                    std::ifstream input(path, std::ios::binary | std::ios::ate);
                    const auto size = input.tellg();
                    if (size <= 0 || size > static_cast<std::streamoff>(FormFonts::maxBytes)) {
                        error(*this, translate(tr("Choose a readable font file up to 32 MiB.")));
                        return;
                    }
                    auto bytes = std::make_shared<std::string>(static_cast<std::size_t>(size), '\0');
                    input.seekg(0);
                    if (!input.read(bytes->data(), static_cast<std::streamsize>(bytes->size()))) {
                        error(*this, result.files.front());
                        return;
                    }
                    auto selected = font;
                    selected.file = fg::file::utf8(path.filename());
                    selected.face = 0;
                    apply(selected, std::move(bytes));
                }, root() ? dynamic_cast<glw::Window*>(root()->host()) : nullptr);
        });
        embed->setIcon(fged::gl::studioIcon("open"));
        embed->setToolTip(title);
        row->add(std::make_unique<glw::ToolButton>(std::move(embed)));
        if (font != fg::Font{} || data) {
            auto reset = std::make_shared<glw::Action>(tr("Reset to Default"), [apply] { apply({}, {}); });
            reset->setIcon(fged::gl::studioIcon("undo"));
            reset->setToolTip(tr("Reset to Default"));
            row->add(std::make_unique<glw::ToolButton>(std::move(reset)));
        }
        fields.addRow(tr("Font"), std::move(row));
    }

    void controlFields(glw::Widget& body, const FormItem& item, const Control& control, const ControlType& type) {
        if (type.type == "ToolBar") {
            auto& fields = propertySection(body, "Appearance");
            const auto side = toolbarSide(item);
            fields.addRow(tr("Dockable"), std::make_unique<glw::CheckBox>(glw::CheckBox::Props{
                .checked = side.has_value(), .onToggled = [this, id = item.id](bool enabled) {
                    auto changed = form_;
                    changed.find(id)->control()->properties.set("docked", enabled);
                    if (save(std::move(changed))) refreshItemDetails(id);
                }}));
            if (side) {
                choiceField(fields, tr("Initial side"), *side, dockSides, [this, id = item.id](glw::DockSide value) {
                    auto changed = form_;
                    const auto& choice = *std::ranges::find(dockSides, value, &FormChoice<glw::DockSide>::value);
                    changed.find(id)->control()->properties.set("side", choice.key);
                    if (save(std::move(changed))) refreshLater();
                });
            }
            const ControlType::Property mode = side ? ControlType::Property{"hideTab", "Hide tab bar", true}
                                                    : ControlType::Property{"vertical", "Vertical", false};
            for (const auto& prop : {ControlType::Property{"showText", "Show text", false}, mode})
                propertyField(fields, prop, control.properties[prop.key], [this, id = item.id, key = prop.key](fg::Json value) {
                    auto changed = form_;
                    changed.find(id)->control()->properties.set(key, value);
                    if (save(std::move(changed))) refreshLater();
                });
            menuFields(body, item);
            if (hasLocalActions(item)) eventField(propertySection(body, "Events"), item.id, "Action Triggered");
            return;
        }
        if (type.type == "MenuBar") {
            const auto* windowMenu = form_.titleBarMenu();
            propertySection(body, "Appearance").addRow(tr("Show in title bar"),
                std::make_unique<glw::CheckBox>(glw::CheckBox::Props{
                    .checked = windowMenu && windowMenu->id == item.id,
                    .onToggled = [this, id = item.id](bool enabled) {
                        auto changed = form_;
                        if (enabled) form_.forEachControl([&](const FormItem& other) {
                            if (other.id != id && other.control()->type == "MenuBar" &&
                                other.control()->properties["titleBar"].asBool())
                                changed.find(other.id)->control()->properties.set("titleBar", false);
                        });
                        changed.find(id)->control()->properties.set("titleBar", enabled);
                        if (save(std::move(changed))) refreshItemDetails(id);
                    }}));
            menuFields(body, item);
            if (hasLocalActions(item)) eventField(propertySection(body, "Events"), item.id, "Action Triggered");
            return;
        }
        if (type.type == "Spacer") return;
        auto& appearance = propertySection(body, "Appearance");
        if (type.type == "Button" || type.type == "Image") {
            const auto key = type.type == "Image" ? "image" : "icon";
            resourceField(appearance, control.properties[key], [this, id = item.id, key](fg::Json resource) {
                auto changed = form_;
                if (auto* edited = changed.find(id); edited && edited->control()) {
                    edited->control()->properties.set(key, std::move(resource));
                    if (save(std::move(changed))) refreshItemDetails(id);
                }
            }, type.type == "Image");
        }
        if (type.type == "UserControl" && callbacks_.project) {
            const auto source = control.properties["source"].asString();
            if (source.starts_with("form:")) {
                std::vector<std::string> ids;
                std::vector<glw::LocalizedText> names;
                for (const auto& [key, form] : callbacks_.project->forms) {
                    if (!callbacks_.project->canEmbed(callbacks_.activeForm(), key)) continue;
                    ids.push_back(key);
                    names.emplace_back(form.logic.name);
                }
                const auto index = std::ranges::find(ids, source.substr(5)) - ids.begin();
                appearance.addRow(tr("Form"), std::make_unique<glw::ComboBox>(glw::ComboBox::Props{
                    .items = std::move(names), .current = size_t(index),
                    .onChanged = [this, id = item.id, ids](size_t i) {
                        auto changed = form_;
                        changed.find(id)->control()->properties.set("source", "form:" + ids.at(i));
                        if (save(std::move(changed), "events:source:" + id)) refreshItemDetails(id);
                    }}));
                appearance.addRow(tr("Design"), std::make_unique<glw::Button>(tr("Open Form"),
                    [this, key = source.substr(5)] { openForm(key); }));
            } else appearance.addRow(tr("Source"), std::make_unique<glw::Label>(glw::LocalizedText(source)));
            embeddedEventFields(body, item);
        }
        if (type.type == "ComboBox" || type.type == "ListView") namedFields(body, item, itemRows);
        else if (type.type == "TableView") namedFields(body, item, columnRows);
        else if (type.type == "TreeView") namedFields(body, item, treeRows);
        auto* axes = type.type == "LineChart" ? &propertySection(body, "Axes") : nullptr;
        const bool hasEvents = std::ranges::any_of(type.events, [](const ControlType::Event& event) { return !event.advanced; });
        auto* events = hasEvents ? &propertySection(body, "Events") : nullptr;
        if (type.type == "LineChart" || type.type == "BarChart" || type.type == "ScatterChart" || type.type == "Histogram") dataFields(body, item, seriesRows);
        else if (type.type == "PieChart") dataFields(body, item, sliceRows);
        else if (type.type == "TreeMap") dataFields(body, item, tileRows);
        const bool hasAdvanced = std::ranges::any_of(type.properties, [](const auto& field) {
                                     return field.advanced && !isFontProperty(field.key);
                                 }) ||
                                 std::ranges::any_of(type.events, &ControlType::Event::advanced);
        auto* advanced = hasAdvanced ? &section(body, "Advanced", false).addContent(std::make_unique<PropertyGrid>()) : nullptr;
        glw::TextEdit* initialEditor = nullptr;
        for (const auto& field : type.properties) {
            const std::string_view key = field.key;
            if (isFontProperty(key)) {
                if (key == "fontSize") fontField(appearance, item);
                continue;
            }
            if (type.type == "UserControl" && key == "source") continue;
            if (type.type == "Gauge" && key == "startAngle" && control.properties["autoStart"].asBool(true)) continue;
            if (type.type == "TextEdit" && key == "text") {
                auto editor = std::make_unique<glw::TextEdit>();
                editor->setFramed(true);
                editor->setLineNumbers(false);
                editor->setCurrentLineHighlighted(false);
                editor->setMinimumSize({100, 92});
                editor->setFixedHeight(104);
                editor->setWrap(true);
                loadInitialText(*editor, control);
                const auto update = [this, id = item.id, view = editor.get()] {
                    auto changed = form_;
                    storeInitialText(*changed.find(id)->control(), *view);
                    if (save(std::move(changed), "text:" + id)) refreshLater();
                };
                editor->setOnChanged(update);
                editor->setOnFormattingChanged(update);
                auto column = std::make_unique<glw::Widget>();
                stack(*column);
                auto& initialText = column->add(std::move(editor));
                initialEditor = &initialText;
                auto& format = column->add(std::make_unique<glw::Button>(tr("Format text…"), [this, id = item.id, &initialText] {
                    const auto* source = form_.find(id);
                    if (!source || !source->control()) return;
                    const auto styled = callbacks_.project ? callbacks_.project->styled(*source) : *source;
                    showInitialTextEditor(*this, *styled.control(), [this, id, alive = std::weak_ptr<int>(alive_)](const auto& view) {
                        if (alive.expired()) return;
                        auto changed = form_;
                        auto* target = changed.find(id);
                        if (!target || !target->control()) return;
                        storeInitialText(*target->control(), view);
                        if (target->control()->properties == form_.find(id)->control()->properties &&
                            target->control()->rangeFonts == form_.find(id)->control()->rangeFonts) return;
                        if (save(std::move(changed))) refreshControl(id, true);
                    }, initialText.selection(), callbacks_.project);
                }));
                format.label().setElide(true);
                appearance.addRow(tr("Initial text"), std::move(column));
                continue;
            }
            if ((key == "yMin" || key == "yMax") && control.properties["yMode"].asInt() != 1) continue;
            if ((key == "y2Min" || key == "y2Max") && control.properties["y2Mode"].asInt() != 1) continue;
            if (type.type == "Button" && key == "color" && control.properties["appearance"].asInt() != 3) continue;
            if (key == "maxLines" && controls::textOverflow(control.properties) != controls::TextOverflow::Wrap) continue;
            const bool decoration = key.starts_with("title") || key.starts_with("legend") || key == "textColor";
            auto& group = field.advanced ? *advanced : axes && !decoration ? *axes : appearance;
            auto property = field;
            if (key == "textOverflow") property.initial = static_cast<int>(controls::textOverflow(control.properties));
            if (type.type == "DateEdit" && key == "day") property.maximum = controls::dateEditDayLimit(item);
            propertyField(group, property, control.properties[field.key], [this, id = item.id, key = field.key, initialEditor](fg::Json value) {
                auto changed = form_;
                auto* edited = changed.find(id)->control();
                edited->properties.set(key, std::move(value));
                const std::string_view fieldKey = key;
                if (edited->type == "Gauge" && fieldKey == "autoStart" && !edited->properties[key].asBool() &&
                    edited->properties["startAngle"].isNull())
                    edited->properties.set("startAngle", 270 - edited->properties["sweep"].asFloat(270) / 2);
                if (edited->type == "RadioButton" && (fieldKey == "checked" || fieldKey == "group"))
                    changed.normalizeRadioGroups(id);
                const bool adjustDay = edited->type == "DateEdit" && (fieldKey == "year" || fieldKey == "month");
                if (adjustDay) {
                    const int limit = controls::dateEditDayLimit(*changed.find(id));
                    if (edited->properties["day"].asInt() > limit) edited->properties.set("day", limit);
                }
                if (!save(std::move(changed))) return;
                // Refresh the existing editor in place so selection and undo history survive.
                if (initialEditor && (fieldKey == "lineSpacing" || fieldKey == "letterSpacing" || fieldKey == "textAlignment" ||
                                      fieldKey == "verticalTextAlignment" || fieldKey == "textDirection"))
                    applyInitialTextPlacement(*initialEditor, form_.find(id)->control()->properties);
                const bool details = adjustDay || fieldKey == "autoStart" || fieldKey == "appearance" ||
                                     fieldKey == "yMode" || fieldKey == "y2Mode" || fieldKey == "textOverflow";
                refreshControl(id, details);
            }, key == "color" && type.type != "ColorPicker");
        }
        for (const auto& event : type.events) eventField(event.advanced ? *advanced : *events, item.id, event.name);
    }


    static glw::Icon menuItemIcon(std::string_view kind) {
        if (kind == "separator") return glw::Icon::fromPainter([](glw::paint::Painter& painter, const glw::Rect& rect, glw::Color ink) {
            painter.drawLine({rect.x + rect.width * 0.2f, rect.center().y},
                             {rect.right() - rect.width * 0.2f, rect.center().y}, 1.5f, ink);
        });
        return fged::gl::studioIcon(kind == "submenu" ? "open-function" : "add");
    }

    void resourceField(PropertyGrid& fields, const fg::Json& icon, std::function<void(fg::Json)> apply, bool picture = false) {
        auto row = std::make_unique<glw::Widget>();
        stack(*row, glw::Orientation::Horizontal);
        const auto name = icon["name"].asString();
        const auto title = picture ? tr("Choose image") : tr("Choose SVG icon");
        auto choose = std::make_shared<glw::Action>(title, [this, apply, picture, title] {
            const glw::platform::FileFilter filter = picture ? glw::platform::FileFilter{"PNG, JPEG, SVG", "png;jpg;jpeg;svg"} :
                                                               glw::platform::FileFilter{"SVG", "svg"};
            app_.showFileDialog({.kind = glw::platform::FileDialogKind::Open,
                .title = translate(title), .filters = {filter}},
                [this, alive = std::weak_ptr<int>(alive_), apply, picture, title](glw::platform::FileDialogResult result) {
                    if (alive.expired()) return;
                    if (result.failed()) { error(*this, result.error); return; }
                    if (result.files.empty()) return;
                    const auto path = fg::file::path(result.files.front());
                    std::ifstream input(path, std::ios::binary | std::ios::ate);
                    const auto bytes = input.tellg();
                    if (bytes <= 0 || bytes > (picture ? 32 : 1) * 1024 * 1024) {
                        glw::showMessage(*this, title, picture ? tr("Choose a readable image up to 32 MiB.") :
                            tr("Choose a readable SVG file under 1 MiB."), {tr("Close")});
                        return;
                    }
                    std::string data(static_cast<std::size_t>(bytes), '\0');
                    input.seekg(0);
                    if (!input.read(data.data(), static_cast<std::streamsize>(data.size()))) {
                        error(*this, result.files.front());
                        return;
                    }
                    auto resource = fg::Json::object();
                    resource.set("name", fg::file::utf8(path.filename()));
                    if (picture) {
                        if (!glw::ImageView().setImage(data)) {
                            glw::showMessage(*this, title, tr("Cannot read this image. Choose a PNG, JPEG or SVG file."), {tr("Close")});
                            return;
                        }
                        resource.set("data", fg::base64Encode(data));
                    } else {
                        resource.set("svg", std::move(data));
                        if (resourceIcon(resource).empty()) {
                            glw::showMessage(*this, title, tr("The file is not a valid SVG icon."), {tr("Close")});
                            return;
                        }
                    }
                    apply(std::move(resource));
                }, root() ? dynamic_cast<glw::Window*>(root()->host()) : nullptr);
        });
        auto image = resourceIcon(icon);
        choose->setIcon(image.empty() ? fged::gl::studioIcon("open") : std::move(image));
        row->add(std::make_unique<glw::ToolButton>(std::move(choose)));
        auto label = std::make_unique<glw::Label>(glw::Label::Props{
            .text = name.empty() ? tr("None") : glw::LocalizedText(name), .muted = name.empty(), .elide = true});
        label->setStretch(1);
        row->add(std::move(label));
        if (!name.empty()) {
            auto remove = std::make_shared<glw::Action>(picture ? tr("Remove image") : tr("Remove icon"), [apply] { apply(fg::Json::object()); });
            remove->setIcon(fged::gl::studioIcon("delete"));
            row->add(std::make_unique<glw::ToolButton>(std::move(remove)));
        }
        fields.addRow(picture ? tr("Image") : tr("Icon"), std::move(row));
    }

    const fg::Json& menuRows(const FormItem& item) const {
        const auto& saved = item.control()->properties["menus"];
        if (saved.isArray()) return saved;
        return findControl(catalog_, item.control()->type).properties.front().initial;
    }

    fg::Json& editableMenus(FormItem& item) const {
        auto& rows = item.control()->properties["menus"];
        if (!rows.isArray()) rows = menuRows(item);
        return rows;
    }

    static fg::Json* menuRow(fg::Json& rows, const MenuPath& path) {
        fg::Json* entry = nullptr;
        auto* level = &rows;
        for (const auto index : path) {
            if (!level->isArray() || index >= level->size()) return nullptr;
            entry = &level->items()[index];
            level = &(*entry)["items"];
        }
        return entry;
    }

    static bool hasMenuKey(const fg::Json& entries, const std::string& key) {
        for (const auto& row : entries.items())
            if (row["id"].asString() == key || hasMenuKey(row["items"], key)) return true;
        return false;
    }

    void addMenuRow(const std::string& id, const MenuPath& path, std::string_view kind, const std::string& action = {}) {
        if (kind == "action" && action.empty() && callbacks_.project) {
            addAction(id, path);
            return;
        }
        auto changed = form_;
        if (appendMenuRow(changed, id, path, kind, action) && save(std::move(changed))) refreshItemDetails(id);
    }

    bool appendMenuRow(Form& changed, const std::string& id, const MenuPath& path, std::string_view kind, const std::string& action) {
        auto* item = changed.find(id);
        if (!item || path.size() >= Form::maxDepth) return false;
        auto& menus = editableMenus(*item);
        auto* parent = menuRow(menus, path);
        if (!path.empty() && !parent) return false;
        auto& entries = parent ? (*parent)["items"] : menus;
        if (!entries.isArray()) entries = fg::Json::array();
        auto row = fg::Json::object();
        if (!path.empty() || item->control()->type == "ToolBar") row.set("kind", std::string(kind));
        if (kind == "action") {
            std::size_t n = 1;
            std::string key;
            do { key = "action" + std::to_string(n++); } while (hasMenuKey(menus, key));
            row.set("id", key);
            if (!action.empty()) row.set("action", action);
            else row.set("text", translate(tr("Action {number}").arg("number", std::to_string(n - 1))));
        } else if (kind != "separator") {
            row.set("text", translate(path.empty() ? tr("Menu") : tr("Submenu")));
            row.set("items", fg::Json::array());
        }
        entries.push(std::move(row));
        return true;
    }

    void removeMenuRow(const std::string& id, MenuPath path) {
        auto changed = form_;
        auto* item = changed.find(id);
        if (!item || path.empty()) return;
        auto& menus = editableMenus(*item);
        const auto index = path.back();
        path.pop_back();
        auto* parent = menuRow(menus, path);
        if (!path.empty() && !parent) return;
        auto& entries = (parent ? (*parent)["items"] : menus).items();
        if (index >= entries.size()) return;
        entries.erase(entries.begin() + index);
        if (save(std::move(changed))) refreshItemDetails(id);
    }

    void editMenuLabel(const std::string& id, const MenuPath& path) {
        const auto* item = form_.find(id);
        if (!item) return;
        auto menus = menuRows(*item);
        const auto* row = menuRow(menus, path);
        if (!row) return;
        const auto kind = (*row)["kind"].asString();
        if (kind == "separator") {
            glw::showMessage(*this, tr("Remove separator?"), {}, {tr("Remove"), tr("Cancel")},
                [this, alive = std::weak_ptr<int>(alive_), id, path](auto choice) {
                    if (!alive.expired() && choice == 0u) removeMenuRow(id, path);
                });
            return;
        }
        auto text = std::make_shared<std::string>((*row)["text"].asString());
        auto edit = std::make_unique<glw::LineEdit>(glw::LineEdit::Props{
            .text = *text, .onChanged = [text](const std::string& value) { *text = value; }
        });
        edit->setMinimumSize({240, 0});
        edit->selectAll();
        glw::showDialog(*this, {.title = tr("Edit menu text"), .content = std::move(edit),
            .buttons = {tr("Save"), tr("Cancel"), tr("Remove")},
            .onClosed = [this, alive = std::weak_ptr<int>(alive_), id, path, text](auto choice) {
                if (alive.expired()) return;
                if (choice == 2u) {
                    removeMenuRow(id, path);
                } else if (choice == 0u && !text->empty()) {
                    auto changed = form_;
                    auto* item = changed.find(id);
                    if (!item) return;
                    if (auto* row = menuRow(editableMenus(*item), path)) {
                        row->set("text", *text);
                        if (save(std::move(changed))) refreshItemDetails(id);
                    }
                }
            }});
    }

    std::vector<glw::MenuItem> designMenuItems(const std::string& id, const MenuPath& path, const fg::Json& menu) {
        const auto edit = [this, id, alive = std::weak_ptr<int>(alive_)](MenuPath entry) {
            return [this, id, entry = std::move(entry), alive] {
                if (!alive.expired()) editMenuLabel(id, entry);
            };
        };
        std::vector<glw::MenuItem> items;
        const auto& entries = menu["items"];
        for (std::size_t i = 0; i < entries.size(); ++i) {
            const auto& entry = entries[i];
            auto child = path;
            child.push_back(i);
            const auto kind = entry["kind"].asString("action");
            const auto shared = std::ranges::find(actions(), entry["action"].asString(), &FormAction::id);
            if (shared != actions().end()) {
                items.push_back({.text = glw::LocalizedText(shared->displayName()), .onTriggered = [this, key = shared->key()] { select(key); },
                                 .shortcut = glw::LocalizedText(shared->settings["shortcut"].asString()),
                                 .icon = resourceIcon(shared->settings["icon"])});
            } else if (kind == "submenu") {
                items.push_back({.text = glw::LocalizedText(entry["text"].asString()), .items = designMenuItems(id, child, entry),
                                 .icon = resourceIcon(entry["icon"])});
            } else if (kind == "separator") {
                items.push_back({.text = tr("Separator"), .onTriggered = edit(child), .icon = menuItemIcon("separator")});
            } else {
                items.push_back({.text = glw::LocalizedText(entry["text"].asString()), .onTriggered = edit(child),
                    .checked = entry["checkable"].asBool() ? std::optional{entry["checked"].asBool()} : std::nullopt,
                    .icon = resourceIcon(entry["icon"])});
            }
        }
        if (!items.empty()) items.push_back(glw::MenuItem::separatorItem());
        items.push_back({.text = tr("Edit menu text"), .onTriggered = edit(path), .icon = fged::gl::studioIcon("rename")});
        if (path.size() < Form::maxDepth) {
            const auto add = [this, id, path, &items](const char* label, const char* kind) {
                items.push_back({.text = tr(label), .onTriggered = [this, id, path, kind, alive = std::weak_ptr<int>(alive_)] {
                    if (!alive.expired()) addMenuRow(id, path, kind);
                }, .icon = menuItemIcon(kind)});
            };
            if (actions().empty()) add("Add action", "action");
            else items.push_back({.text = tr("Add action"), .items = actionChoices(id, path), .icon = menuItemIcon("action")});
            add("Add separator", "separator");
            add("Add submenu", "submenu");
        }
        return items;
    }

    std::unique_ptr<DesignMenuBar> designMenuView(const FormItem& item, bool titleBar) {
        auto row = std::make_unique<DesignMenuBar>(titleBar, [this, id = item.id] {
            if (selection_ != id) select(id);
        });
        auto bar = std::make_unique<glw::MenuBar>();
        std::vector<glw::MenuItem> menus;
        const auto& entries = menuRows(item);
        for (std::size_t i = 0; i < entries.size(); ++i)
            menus.push_back({.text = glw::LocalizedText(entries[i]["text"].asString()), .items = designMenuItems(item.id, {i}, entries[i])});
        bar->setMenus(std::move(menus));
        bar->setAlignment(glw::Alignment::Start, glw::Alignment::Center);
        if (!titleBar) {
            auto handle = std::make_unique<DragHandle>(glw::DragData{formItemDrag, item.id},
                [this, id = item.id] { canvasSelect(id); });
            handle->setAlignment(glw::Alignment::Start, glw::Alignment::Center);
            handle->setToolTip(tr("Drag to the layout"));
            handle->add(std::make_unique<PaletteGlyph>(Glyph::MenuBar));
            row->add(std::move(handle));
        }
        if (entries.size()) row->add(std::move(bar));
        auto add = std::make_unique<glw::Button>("+", [this, id = item.id] { addMenuRow(id, {}, "menu"); });
        add->setAlignment(glw::Alignment::Start, glw::Alignment::Center);
        add->setToolTip(tr("Add menu"));
        row->add(std::move(add));
        if (titleBar) {
            auto title = std::make_unique<glw::Label>(glw::Label::Props{
                .text = glw::LocalizedText(form_.logic.name), .muted = true, .elide = true});
            title->setAlignment(glw::Alignment::End, glw::Alignment::Center);
            title->setStretch(1);
            row->add(std::move(title));
        }
        row->setSelected(item.id == selection_);
        menus_.emplace(item.id, row.get());
        return row;
    }

    void menuFields(glw::Widget& body, const FormItem& item) {
        const bool toolbar = item.control()->type == "ToolBar";
        auto& panel = section(body, toolbar ? "Actions" : "Menus");
        if (toolbar) {
            auto separator = std::make_shared<glw::Action>(tr("Add separator"), [this, id = item.id] { addMenuRow(id, {}, "separator"); });
            separator->setIcon(menuItemIcon("separator"));
            panel.addAction(std::move(separator));
        }
        auto add = std::make_shared<glw::Action>(toolbar ? tr("Add action") : tr("Add menu"));
        add->setIcon(fged::gl::studioIcon("add"));
        auto& button = panel.addAction(add);
        add->setOnTriggered([this, id = item.id, toolbar, &button] {
            if (toolbar && !actions().empty())
                glw::showMenu(button, {0, 0, button.size().width, button.size().height}, actionChoices(id, {}));
            else addMenuRow(id, {}, toolbar ? "action" : "menu");
        });
        const auto& rows = menuRows(item);
        for (std::size_t i = 0; i < rows.size(); ++i) menuRowFields(panel, item.id, {i}, rows[i]);
    }

    void menuRowFields(EditorSection& parent, const std::string& id, const MenuPath& path, const fg::Json& row) {
        const auto kind = path.size() == 1 && form_.find(id)->control()->type == "MenuBar" ? std::string("menu") : row["kind"].asString("action");
        const auto shared = std::ranges::find(actions(), row["action"].asString(), &FormAction::id);
        const auto title = kind == "separator" ? tr("Separator") :
            glw::LocalizedText(shared == actions().end() ? row["text"].asString() : shared->displayName());
        auto& entry = parent.addContent(std::make_unique<EditorSection>(EditorSection::Props{.title = title, .expanded = true}));
        auto remove = std::make_shared<glw::Action>(tr("Remove"), [this, id, path] { removeMenuRow(id, path); });
        remove->setIcon(fged::gl::studioIcon("delete"));
        entry.addAction(std::move(remove));
        if (kind == "separator") return;
        auto& fields = entry.addContent(std::make_unique<PropertyGrid>());
        const auto edit = [this, id, path, section = &entry](const char* key, fg::Json value) {
            auto changed = form_;
            auto* item = changed.find(id);
            if (!item) return;
            auto& menus = editableMenus(*item);
            auto* entry = menuRow(menus, path);
            if (!entry) return;
            const std::string_view field = key;
            const auto text = value.asString();
            if (field == "id" && (text.empty() || text == (*entry)["id"].asString() || hasMenuKey(menus, text))) return;
            entry->set(key, std::move(value));
            if (save(std::move(changed))) {
                if (field == "text") section->setTitle(glw::LocalizedText(text));
                if (field == "checkable" || field == "icon" || field == "action") refreshItemDetails(id);
                else refreshLater();
            }
        };
        const auto field = [&](const ControlType::Property& property) {
            propertyField(fields, property, row[property.key], [edit, key = property.key](fg::Json value) {
                edit(key, std::move(value));
            });
        };
        if (kind == "action" && !actions().empty()) {
            std::vector<glw::LocalizedText> names;
            std::vector<std::string> ids;
            if (shared == actions().end()) { names.push_back(tr("Local action")); ids.push_back(""); }
            for (const auto& action : actions()) {
                names.emplace_back(action.displayName());
                ids.push_back(action.id);
            }
            fields.addRow(tr("Action"), std::make_unique<glw::ComboBox>(glw::ComboBox::Props{
                .items = std::move(names), .current = shared == actions().end() ? 0u : std::size_t(shared - actions().begin()),
                .onChanged = [edit, ids = std::move(ids)](size_t index) { edit("action", ids[index]); }}));
            if (shared != actions().end()) {
                fields.addRow(tr("Details"), std::make_unique<glw::Button>(tr("Edit action"), [this, key = shared->key()] {
                    defer([this, key] { select(key); });
                }));
                eventField(fields, shared->key(), "Triggered");
                return;
            }
        }
        field({"text", "Text", ""});
        if (kind != "menu") {
            field({"enabled", "Enabled", true});
            resourceField(fields, row["icon"], [edit](fg::Json icon) { edit("icon", std::move(icon)); });
        }
        if (kind == "action") {
            fields.addRow(tr("Key"), std::make_unique<KeyEdit>(row["id"].asString(), [this, id](const auto& key) {
                const auto* item = form_.find(id);
                return item && !hasMenuKey(menuRows(*item), key);
            }, [edit](fg::Json value) { edit("id", std::move(value)); }));
            field({"checkable", "Checkable", false});
            if (row["checkable"].asBool()) field({"checked", "Initially checked", false});
            return;
        }
        const auto& children = row["items"];
        for (std::size_t i = 0; i < children.size(); ++i) {
            auto child = path;
            child.push_back(i);
            menuRowFields(entry, id, child, children[i]);
        }
        if (path.size() < Form::maxDepth) {
            auto add = std::make_shared<glw::Action>(tr("Add menu item"));
            add->setIcon(fged::gl::studioIcon("add"));
            auto& button = entry.addAction(add);
            add->setOnTriggered([this, id, path, &button] {
                std::vector<glw::MenuItem> choices;
                const auto choice = [&](const char* label, const char* type) {
                    choices.push_back({.text = tr(label), .onTriggered = [this, id, path, type, alive = std::weak_ptr<int>(alive_)] {
                        if (!alive.expired()) addMenuRow(id, path, type);
                    }, .icon = menuItemIcon(type)});
                };
                if (actions().empty()) choice("Add action", "action");
                else choices.push_back({.text = tr("Add action"), .items = actionChoices(id, path), .icon = menuItemIcon("action")});
                choice("Add separator", "separator");
                choice("Add submenu", "submenu");
                glw::showMenu(button, {0, 0, button.size().width, button.size().height}, std::move(choices));
            });
        }
    }

    void selectParentField(PropertyGrid& fields, const fg::Json& data, const fg::Json& row, const char* label,
                           std::function<void(fg::Json)> change) {
        std::vector<glw::LocalizedText> labels{tr("Root")};
        std::vector<std::string> parents{std::string{}};
        const auto current = row["parent"].asString();
        const auto own = row["id"].asString();
        std::size_t selected = 0;
        for (const auto& candidate : data.items()) {
            auto parent = candidate["id"].asString();
            auto ancestor = parent;
            for (std::size_t remaining = data.size(); !ancestor.empty() && ancestor != own && remaining > 0; --remaining) {
                const auto match = std::ranges::find_if(data.items(), [&](const fg::Json& other) { return other["id"].asString() == ancestor; });
                ancestor = match == data.items().end() ? std::string{} : (*match)["parent"].asString();
            }
            if (!ancestor.empty()) continue;
            if (parent == current) selected = parents.size();
            labels.emplace_back(candidate["label"].asString(parent));
            parents.push_back(std::move(parent));
        }
        fields.addRow(tr(label), std::make_unique<glw::ComboBox>(glw::ComboBox::Props{
            .items = std::move(labels), .current = selected,
            .onChanged = [change, parents = std::move(parents)](std::size_t index) { change(parents[index]); }
        }));
    }

    EditorSection& dataSection(glw::Widget& body, const FormItem& item, ChartRows rows) {
        auto& pane = section(body, rows.section);
        auto add = std::make_shared<glw::Action>(tr(rows.add), [this, id = item.id, rows] { editDataRows(id, rows, std::nullopt); });
        add->setIcon(fged::gl::studioIcon("add"));
        pane.addAction(std::move(add));
        return pane;
    }

    void namedFields(glw::Widget& body, const FormItem& item, ChartRows rows) {
        const auto& data = item.control()->properties[rows.key];
        auto& pane = dataSection(body, item, rows);
        if (item.control()->type == "ComboBox" && !data.items().empty()) {
            auto& fields = pane.addContent(std::make_unique<PropertyGrid>());
            const auto initial = item.control()->properties["selected"].asString();
            std::vector<glw::LocalizedText> labels{tr("First item")};
            std::vector<std::string> keys{std::string{}};
            std::size_t selected = 0;
            for (const auto& row : data.items()) {
                const auto key = row["id"].asString();
                if (key == initial) selected = keys.size();
                labels.emplace_back(row["label"].asString(key));
                keys.push_back(key);
            }
            fields.addRow(tr("Initial selection"), std::make_unique<glw::ComboBox>(glw::ComboBox::Props{
                .items = std::move(labels), .current = selected,
                .onChanged = [this, id = item.id, keys = std::move(keys)](std::size_t index) {
                    auto changed = form_;
                    changed.find(id)->control()->properties.set("selected", keys[index]);
                    if (save(std::move(changed))) refreshLater();
                }
            }));
        }
        for (std::size_t index = 0; index < data.size(); ++index) {
            const auto& row = data[index];
            auto& entry = pane.addContent(std::make_unique<EditorSection>(EditorSection::Props{
                .title = glw::LocalizedText(row["label"].asString(row["id"].asString())), .expanded = index < 2}));
            auto remove = std::make_shared<glw::Action>(tr("Remove"), [this, id = item.id, rows, index] { editDataRows(id, rows, index); });
            remove->setIcon(fged::gl::studioIcon("delete"));
            entry.addAction(std::move(remove));
            auto& fields = entry.addContent(std::make_unique<PropertyGrid>());
            const auto change = [this, id = item.id, rows, index, header = &entry](std::string_view key, fg::Json value) {
                auto changed = form_;
                auto* selected = changed.find(id);
                if (!selected) return;
                auto& properties = selected->control()->properties;
                auto& entries = properties[rows.key].items();
                if (index >= entries.size()) return;
                const auto text = value.asString();
                if (key == "id") {
                    const auto old = entries[index]["id"].asString();
                    if (text.empty() || std::ranges::any_of(entries, [&](const fg::Json& candidate) { return candidate["id"].asString() == text; }))
                        return;
                    for (auto& candidate : entries)
                        if (candidate["parent"].asString() == old) candidate.set("parent", text);
                    if (properties["selected"].asString() == old) properties.set("selected", text);
                }
                entries[index].set(std::string(key), std::move(value));
                if (!save(std::move(changed))) return;
                if (key == "label") header->setTitle(glw::LocalizedText(text));
                if (key == "id" || key == "parent") refreshItemDetails(id);
                else refreshLater();
            };
            fields.addRow(tr("Key"), rowKey(item, rows.key, row, [change](fg::Json value) { change("id", std::move(value)); }));
            propertyField(fields, {"label", "Label", ""}, row["label"], [change](fg::Json value) { change("label", std::move(value)); });
            if (rows.parent)
                selectParentField(fields, data, row, rows.parent, [change](fg::Json value) { change("parent", std::move(value)); });
        }
    }

    std::unique_ptr<KeyEdit> rowKey(const FormItem& item, const char* rows, const fg::Json& row,
                                    std::function<void(fg::Json)> apply) {
        return std::make_unique<KeyEdit>(row["id"].asString(), [this, id = item.id, rows](const auto& key) {
            const auto* current = form_.find(id);
            return current && std::ranges::none_of(current->control()->properties[rows].items(),
                [&](const fg::Json& entry) { return entry["id"].asString() == key; });
        }, std::move(apply));
    }

    void dataFields(glw::Widget& body, const FormItem& item, ChartRows rows) {
        const char* key = rows.key;
        const auto& data = item.control()->properties[key];
        auto& pane = dataSection(body, item, rows);
        for (std::size_t i = 0; i < data.size(); ++i) {
            const auto& row = data[i];
            const auto title = row["label"].asString(row["id"].asString());
            auto& entry = pane.addContent(std::make_unique<EditorSection>(EditorSection::Props{
                .title = glw::LocalizedText(title), .expanded = i < 2}));
            auto& fields = entry.addContent(std::make_unique<PropertyGrid>());
            auto change = [this, id = item.id, key, i, rowLabel = &entry](const char* column, fg::Json value) {
                auto changed = form_;
                auto& edited = *changed.find(id);
                auto& entries = edited.control()->properties[key].items();
                if (i >= entries.size()) return;
                if (std::string_view(column) == "id") {
                    const auto& next = value.asString();
                    if (next.empty() || next.find_first_of("\x1d\x1e\x1f") != std::string::npos) return;
                    const auto old = entries[i]["id"].asString();
                    if (old == next || std::ranges::any_of(entries, [&](const fg::Json& row) { return row["id"].asString() == next; })) return;
                    for (auto& row : entries) if (row["parent"].asString() == old) row.set("parent", next);
                }
                const auto label = value.asString();
                entries[i].set(column, std::move(value));
                if (std::string_view(column) == "parent") {
                    try { findControl(catalog_, edited.control()->type).create(edited, {}); }
                    catch (const std::exception& e) { error(*this, e.what()); refreshItemDetails(id); return; }
                }
                if (!save(std::move(changed))) return;
                if (std::string_view(column) == "label") rowLabel->setTitle(glw::LocalizedText(label));
                refreshControl(id, std::string_view(column) == "id" || std::string_view(column) == "parent");
            };
            const auto add = [&](const ControlType::Property& field) {
                propertyField(fields, field, row[field.key],
                    [change, column = field.key](fg::Json value) { change(column, std::move(value)); },
                    item.control()->type == "LineChart" || rows.parent != nullptr);
            };
            fields.addRow(tr("Key"), rowKey(item, key, row, [change](fg::Json value) { change("id", std::move(value)); }));
            add({"label", "Label", ""});
            if (rows.parent) {
                add({"value", "Value", 1.0, {}, 0, 1e12});
                selectParentField(fields, data, row, rows.parent, [change](fg::Json value) { change("parent", std::move(value)); });
            } else {
                add({"values", "Initial values", ""});
                if (item.control()->type == "ScatterChart" || item.control()->type == "Histogram")
                    add({"capacity", "Point limit", 0, {}, 0, 1000000});
                if (item.control()->type == "ScatterChart") add({"trend", "Trend line", false});
                if (item.control()->type == "LineChart") {
                    add({"mode", "Drawing mode", 0, {"Line", "Area", "Steps"}});
                    add({"markers", "Markers", true});
                    add({"secondAxis", "Second Y axis", false});
                    add({"capacity", "Point limit", 0, {}, 0, 1000000});
                }
            }
            add({"color", "Color", ""});
            entry.addContent(std::make_unique<glw::Button>(tr("Remove"), [this, id = item.id, rows, i] {
                editDataRows(id, rows, i);
            }));
        }
    }

    void editDataRows(const std::string& id, ChartRows chart, std::optional<std::size_t> remove) {
        auto changed = form_;
        auto& data = changed.find(id)->control()->properties[chart.key];
        if (!data.isArray()) data = fg::Json::array();
        auto& rows = data.items();
        if (remove) {
            if (*remove >= rows.size()) return;
            const auto old = rows[*remove]["id"].asString();
            const auto parent = rows[*remove]["parent"].asString();
            for (auto& row : rows) if (row["parent"].asString() == old) row.set("parent", parent);
            rows.erase(rows.begin() + *remove);
        } else {
            std::size_t n = rows.size() + 1;
            std::string name;
            do { name = std::string(chart.name) + " " + std::to_string(n++); }
            while (std::ranges::any_of(rows, [&](const fg::Json& row) { return row["id"].asString() == name; }));
            auto row = fg::Json::object();
            row.set("id", name);
            row.set("label", name);
            data.push(std::move(row));
        }
        if (!save(std::move(changed))) return;
        if (!remove) sectionOpen_[chart.section] = true;
        refreshControl(id, true);
    }

    std::unique_ptr<glw::Widget> itemView(const FormItem& item, const FormItem* titleMenu, bool inDock, LayoutKind parent) {
        if (&item == titleMenu) {
            auto placeholder = std::make_unique<glw::Widget>();
            placeholder->setVisible(false);
            return placeholder;
        }
        std::function<void()> selectItem;
        if (item.control() && item.control()->type != "MenuBar")
            selectItem = [this, id = item.id] { canvasSelect(id); };
        auto frame = std::make_unique<SlotFrame>(itemBody(item, titleMenu, inDock), item.placement, parent,
            std::move(selectItem), glw::DragData{formItemDrag, item.id},
            [this, id = item.id](glw::Size size, bool commit) { resizeSlot(id, size, commit); });
        frame->setSelected(item.id == selection_);
        items_[item.id] = frame.get();
        canvasItems_[item.id] = frame.get();
        return frame;
    }

    std::unique_ptr<glw::Widget> itemBody(const FormItem& item, const FormItem* titleMenu, bool inDock) {
        if (const auto* layout = item.layout()) {
            auto body = layoutView(item.id, *layout, titleMenu, inDock);
            if (layout->groupBox) return std::make_unique<FormGroupBox>(item.title, std::move(body), layout->showTitle);
            if (!layout->panelExpanded) return body;
            // Leave the drop surface accessible even when the panel starts closed at runtime.
            auto panel = std::make_unique<glw::CollapsiblePanel>(glw::CollapsiblePanel::Props{
                .title = glw::LocalizedText(item.title), .expanded = true,
                .onToggled = [this, id = item.id](bool) { canvasSelect(id); }});
            panel->addContent(std::move(body));
            return panel;
        }
        if (item.control()->type == "MenuBar") return designMenuView(item, false);
        if (item.control()->type == "UserControl" && callbacks_.project) {
            const auto source = item.control()->properties["source"].asString();
            try {
                const auto* plugins = callbacks_.pluginForms;
                if (source.starts_with("form:")) return formThumbnail(*callbacks_.project, source.substr(5), plugins);
                if (plugins && source.starts_with("plugin:")) {
                    const auto& project = plugins->preview(source);
                    return formThumbnail(project, project.startup, plugins);
                }
            } catch (const std::exception& error) {
                // A missing or invalid plugin must not prevent the user from editing the host form.
                return std::make_unique<glw::Label>(glw::LocalizedText(error.what()));
            }
        }
        const auto& type = findControl(catalog_, item.control()->type);
        std::optional<FormItem> styled;
        if (callbacks_.project && !item.control()->textStyle.empty()) styled = callbacks_.project->styled(item);
        const auto& display = styled ? *styled : item;
        auto view = type.createWithActions ? type.createWithActions(display, {}, makeActions(actions())) : type.create(display, {});
        if (auto* chart = dynamic_cast<glw::Chart*>(view.get())) chart->setAnimated(false);
        return view;
    }

    std::unique_ptr<glw::Widget> layoutView(const std::string& id, const FormLayout& layout,
                                           const FormItem* titleMenu, bool inDock) {
        if (layout.kind == LayoutKind::Splitter) {
            auto split = std::make_unique<FormSplitter>(layout, [this, titleMenu, inDock](const FormItem& pane) {
                return layoutView(pane.id, *pane.layout(), titleMenu, inDock);
            });
            split->setOnResized([this, id, view = split.get()] {
                auto changed = form_;
                const auto weights = view->weights();
                auto& panes = changed.layout(id)->items;
                if (panes.size() != weights.size()) return;
                for (size_t i = 0; i < weights.size(); ++i) panes[i].placement.stretch = weights[i];
                if (save(std::move(changed))) canvasSelect(id);
            });
            return split;
        }
        // Stacked widgets use design-only tabs so every page stays reachable.
        if (layout.kind == LayoutKind::Tabs) {
            auto tabs = std::make_unique<DesignTabs>(layout, [this, titleMenu, inDock](const FormItem& page) {
                return layoutView(page.id, *page.layout(), titleMenu, inDock);
            }, [this, id] { if (selection_ != id) select(id); });
            if (const auto page = shownTabs_.find(id); page != shownTabs_.end()) tabs->selectKey(page->second);
            auto* view = tabs.get();
            tabs->setOnCurrentChanged([this, id, view](std::optional<std::size_t>) { shownTabs_[id] = view->activeKey(); });
            canvasItems_[id] = view;
            return tabs;
        }
        auto dropSurface = std::make_unique<DockDropSurface>(form_, id,
            [this](glw::DragData data, DropLocation where) { postDrop(std::move(data), std::move(where)); });
        canvasItems_[id] = dropSurface.get();
        auto surface = makeSurface(id);
        surface->setStretch(1);
        if (id.empty()) canvas_ = surface.get();
        buildLayout(*surface, layout, [this, titleMenu, inDock, parent = layout.kind](const FormItem& item) {
            return itemView(item, titleMenu, inDock, parent);
        });
        if (layout.kind != LayoutKind::Grid && layout.items.empty())
            surface->setMinimumSize({layout.margins.horizontal() + 58, layout.margins.vertical() + 38});
        std::unique_ptr<glw::Widget> center = std::move(surface);
        if (layout.scroll) center = makeScrollArea(*layout.scroll, std::move(center));
        if (!hasDockPanels(layout)) {
            dropSurface->add(std::move(center));
            return dropSurface;
        }
        auto area = std::make_unique<DesignerDockArea>(
            [this](const std::string& dockId) { canvasSelect(dockId); },
            [this, alive = std::weak_ptr<int>(alive_)](const std::string& dockId, bool hidden) {
                if (!alive.expired()) setDockTabHidden(dockId, hidden);
            });
        area->setStretch(1);
        area->setCenter(std::move(center));
        for (const auto& dock : layout.docks) {
            area->addPanel({.id = dock.id, .title = glw::LocalizedText(dock.title),
                            .content = layoutView(dock.id, *dock.layout(), titleMenu, true),
                            .closable = false, .animatePageChange = false},
                            nullptr, dock.dock->side, dock.dock->share).setTabBarHidden(dock.dock->tabBarHidden);
        }
        for (const auto& item : layout.items) {
            const auto side = toolbarSide(item);
            if (!side) continue;
            auto bar = itemBody(item, titleMenu, true);
            auto& tools = dynamic_cast<glw::ToolBar&>(*bar);
            tools.setWrapping(true);
            canvasItems_[item.id] = &tools;
            area->addPanel({.id = item.id, .title = glw::LocalizedText(item.displayTitle()), .content = std::move(bar),
                            .closable = false, .animatePageChange = false}, nullptr, *side, 0.05f)
                .setTabBarHidden(item.control()->properties["hideTab"].asBool(true));
        }
        if (inDock) dropSurface->add(frameNestedDockArea(std::move(area)));
        else dropSurface->add(std::move(area));
        return dropSurface;
    }

    void refresh() {
        pendingRefresh_.reset();
        items_.clear();
        menus_.clear();
        surfaces_.clear();
        canvasItems_.clear();
        std::erase_if(shownTabs_, [this](const auto& tab) { return !form_.find(tab.first); });
        while (!canvasHost_->children().empty()) canvasHost_->removeChild(*canvasHost_->children().back());
        updateTheme();
        const auto* titleMenu = form_.titleBarMenu();
        auto layout = layoutView({}, form_.root, titleMenu, false);
        static_cast<FormPage*>(canvasHost_->parent())->show(form_, std::move(layout),
            titleMenu ? designMenuView(*titleMenu, true) : nullptr);
        for (const auto& [key, surface] : surfaces_) surface->setSelected(key == selection_);
    }

    void refreshStructure() {
        refresh();
        inspector_->refresh(form_, selection_, inspectorQuery_);
    }

    // A field may commit on focus loss while a click is still being routed.
    // Merge edits until the event ends. A structural edit supersedes individual charts.
    struct RefreshRequest {
        bool rebuild = false;
        std::set<std::string> charts, details;
    };
    std::optional<RefreshRequest> pendingRefresh_;

    void refreshControl(const std::string& id, bool details) {
        const auto it = items_.find(id);
        const bool chart = it != items_.end() && dynamic_cast<glw::Chart*>(it->second->children().front().get());
        queueRefresh(chart ? id : std::string{}, details ? std::optional(id) : std::nullopt);
    }

    void refreshLater() { queueRefresh({}, {}); }

    void queueRefresh(const std::string& chart, std::optional<std::string> details) {
        if (!pendingRefresh_) {
            pendingRefresh_.emplace();
            defer([this] {
                if (!pendingRefresh_) return;
                auto request = std::move(*pendingRefresh_);
                pendingRefresh_.reset();
                if (request.rebuild) refresh();
                else for (const auto& id : request.charts) {
                    const auto it = items_.find(id);
                    const auto* item = form_.find(id);
                    if (it != items_.end() && item && item->control())
                        it->second->replacePreview(itemBody(*item, nullptr, false));
                }
                if (request.details.contains(selection_)) select(selection_);
            });
        }
        if (chart.empty()) pendingRefresh_->rebuild = true;
        else pendingRefresh_->charts.insert(chart);
        if (details) pendingRefresh_->details.insert(*details);
    }

    bool save(Form changed, std::string key = {}) {
        try {
            if (auto* ui = details_->root(); key.empty() && ui)
                if (auto* field = dynamic_cast<PropertyEdit*>(ui->focusWidget())) key = field->editKey();
            callbacks_.persist(changed, key);
            form_ = std::move(changed);
            return true;
        } catch (const std::exception& e) {
            error(*this, e.what());
            return false;
        }
    }

    std::optional<DropLocation> inspectorDestination(const glw::DragData& data, const std::string& row,
                                                     const std::string& parent, Inspector::DropPosition position) const {
        using Position = Inspector::DropPosition;
        const auto* source = data.format == formItemDrag ? form_.find(data.content) : nullptr;
        if (!source && data.format != paletteDrag && data.format != layoutDrag && data.format != dockDrag) return {};
        const auto* target = position == Position::Into ? form_.layout(row) : nullptr;
        DropLocation where{.container = target ? row : parent};
        const bool intoLayout = target != nullptr;
        if (!target) target = form_.layout(parent);
        if (!target) return {};
        if (hasPages(target->kind) &&
            (data.format != layoutDrag || data.content == "tabs" || data.content == "stacked" || data.content == "splitter" ||
             data.content == "group" || data.content == "panel") &&
            (!source || source->dock || !source->layout() || source->layout()->panelExpanded ||
             source->layout()->groupBox || hasPages(source->layout()->kind))) {
            if (!intoLayout || target->items.empty()) return {};
            const auto shown = shownTabs_.find(row);
            const auto& active = shown == shownTabs_.end() ? target->initialTab : shown->second;
            const auto page = std::ranges::find(target->items, active, &FormItem::id);
            return inspectorDestination(data, page == target->items.end() ? target->items.front().id : page->id, row, Position::Into);
        }
        if (data.format == dockDrag)
            return form_.canAddDock(where.container) ? std::optional{where} : std::nullopt;
        if (source && source->dock)
            return form_.canMove(source->id, where) ? std::optional{where} : std::nullopt;
        if (!intoLayout)
            if (const auto* sibling = form_.find(row); sibling && sibling->dock) return {};
        const auto valid = [&] { return source ? form_.canMove(source->id, where) : form_.canAdd(where); };
        if (target->kind == LayoutKind::Grid) {
            const auto* sourceParent = source ? form_.parentLayout(source->id) : nullptr;
            if (!intoLayout && sourceParent == target) {
                const auto* sibling = form_.find(row);
                if (!sibling) return {};
                where.cell = sibling->cell;
                return valid() ? std::optional{where} : std::nullopt;
            }
            const auto cell = firstVacancy(*target, source, sourceParent == target);
            if (!cell) return {};
            where.cell = *cell;
        } else if (intoLayout) {
            where.index = target->items.size();
        } else {
            const auto sibling = std::ranges::find(target->items, row, &FormItem::id);
            if (sibling == target->items.end()) return {};
            where.index = static_cast<std::size_t>(sibling - target->items.begin()) + (position != Position::Before);
        }
        return valid() ? std::optional{std::move(where)} : std::nullopt;
    }

    static std::optional<Cell> firstVacancy(const FormLayout& grid, const FormItem* source, bool fromSameGrid) {
        const auto cellIndex = [&](int y, int x) { return static_cast<std::size_t>(y) * grid.columns + x; };
        std::vector<bool> occupied(static_cast<std::size_t>(grid.rows) * grid.columns);
        for (const auto& item : grid.items) {
            if (&item == source) continue;
            for (int y = item.cell.row; y < item.cell.row + item.placement.rowSpan; ++y)
                for (int x = item.cell.column; x < item.cell.column + item.placement.columnSpan; ++x)
                    occupied[cellIndex(y, x)] = true;
        }
        const int rows = source ? source->placement.rowSpan : 1;
        const int columns = source ? source->placement.columnSpan : 1;
        for (int y = 0; y <= grid.rows - rows; ++y) {
            for (int x = 0; x <= grid.columns - columns; ++x) {
                const Cell cell{y, x};
                if (fromSameGrid && source->cell == cell) continue;
                bool free = true;
                for (int j = 0; j < rows && free; ++j) {
                    const auto first = occupied.begin() + cellIndex(y + j, x);
                    free = std::none_of(first, first + columns, [](bool used) { return used; });
                }
                if (free) return cell;
            }
        }
        return {};
    }

    void drop(const glw::DragData& data, const DropLocation& where) {
        auto changed = form_;
        if (data.format == formItemDrag) {
            if (changed.move(data.content, where) && save(std::move(changed))) {
                refreshStructure();
                canvasSelect(data.content);
            }
            return;
        }

        const ControlType* type = nullptr;
        FormItem added;
        std::string prefix;
        if (data.format == dockDrag) {
            prefix = "DockWidget";
            added.content = FormLayout{.kind = LayoutKind::Vertical};
            added.dock.emplace();
        } else if (data.format == layoutDrag) {
            if (data.content == "splitter") {
                prefix = "Splitter";
                added.content = FormLayout{.kind = LayoutKind::Splitter};
            } else if (data.content == "group") {
                prefix = "GroupBox";
                added.content = FormLayout{.kind = LayoutKind::Vertical, .groupBox = true};
            } else if (data.content == "tabs") {
                prefix = "TabView";
                added.content = FormLayout{.kind = LayoutKind::Tabs};
            } else if (data.content == "panel") {
                prefix = "CollapsiblePanel";
                added.content = FormLayout{.kind = LayoutKind::Vertical, .panelExpanded = true};
            } else if (data.content == "scroll") {
                prefix = "ScrollArea";
                added.content = FormLayout{.kind = LayoutKind::Vertical, .scroll = ScrollSettings{}};
            } else {
                const auto kind = std::ranges::find(layoutChoices, data.content, &FormChoice<LayoutKind>::key);
                if (kind == layoutChoices.end()) return;
                prefix = kind->label;
                added.content = FormLayout{.kind = kind->value};
            }
        } else if (data.format == paletteDrag) {
            const bool embedded = callbacks_.project && data.content.starts_with("form:");
            if (embedded && !callbacks_.project->canEmbed(callbacks_.activeForm(), data.content.substr(5))) {
                error(*this, translate(tr("A form cannot contain itself.")));
                return;
            }
            const bool component = embedded || (callbacks_.pluginForms && callbacks_.pluginForms->files().contains(data.content));
            const auto found = std::ranges::find(catalog_, component ? std::string("UserControl") : data.content, &ControlType::type);
            if (found == catalog_.end()) return;
            type = &*found;
            prefix = type->type;
            added.content = Control{type->type};
            if (callbacks_.project && (prefix == "MenuBar" || prefix == "ToolBar")) {
                auto entries = fg::Json::array();
                if (prefix == "MenuBar") entries = fg::Json::parse(R"([{"text":"&File","items":[]}])");
                added.control()->properties.set("menus", std::move(entries));
            }
            if (component) {
                added.control()->properties.set("source", data.content);
                if (embedded) {
                    prefix = "EmbeddedForm";
                    added.name = callbacks_.project->resolve(data.content).logic.name;
                } else added.name = fg::file::utf8(fg::file::path(data.content.substr(data.content.find('/') + 1)).stem());
            }
        } else {
            return;
        }
        std::erase_if(prefix, [](char c) {
            return std::string_view("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789").find(c) == std::string_view::npos;
        });
        if (prefix.empty()) prefix = "Item";
        size_t n = 1;
        std::string id;
        do { id = prefix + std::to_string(n++); } while (changed.find(id) || callbacks_.isIdReserved(id));
        added.id = added.title = id;
        if (!changed.add(std::move(added), where)) return;
        std::vector<std::string> pages;
        const int count = prefix == "TabView" || prefix == "Splitter" ? 2 : 0;
        for (int i = 0; i < count; ++i) {
            auto page = addTabPage(changed, id);
            if (page.empty()) return;
            pages.push_back(std::move(page));
        }
        if (!save(std::move(changed))) return;
        callbacks_.itemAdded(*form_.find(id));
        for (const auto& page : pages) callbacks_.itemAdded(*form_.find(page));
        refreshStructure();
        canvasSelect(id);
    }

    glw::Application& app_;
    Form& form_;
    const ControlCatalog& catalog_;
    DesignerCallbacks callbacks_;
    glw::TabView* formTabs_ = nullptr;
    bool syncingTabs_ = false;
    bool formsExpanded_ = true;
    bool actionsExpanded_ = true;
    FormActions actionRows_;
    glw::ScrollArea* projectPanel_ = nullptr;
    glw::Widget* canvasHost_ = nullptr;
    LayoutSurface* canvas_ = nullptr;
    std::string inspectorQuery_, detailsQuery_;
    ToolPanelScroll* details_ = nullptr;
    std::string detailsForm_;
    Inspector* inspector_ = nullptr;
    std::map<std::string, SlotFrame*> items_;
    std::map<std::string, std::string> eventControls_;
    SlotAxisEditor *widthEditor_ = nullptr, *heightEditor_ = nullptr;
    std::map<std::string, DesignMenuBar*> menus_;
    std::map<std::string, LayoutSurface*> surfaces_;
    std::map<std::string, glw::Widget*> canvasItems_;
    std::map<std::string, std::string> shownTabs_;
    std::map<std::string, bool> sectionOpen_;
    std::string selection_;
    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
    std::shared_ptr<glw::Action> deleteAction_;
};

}

DesignerWorkspace makeDesigner(glw::Application& app, Form& form, const ControlCatalog& catalog, DesignerCallbacks callbacks) {
    auto design = std::make_unique<Designer>(app, form, catalog, std::move(callbacks));
    auto rootLayout = design->rootLayoutAction();
    auto deleteItem = design->deleteAction();
    auto import = design->importAction();
    auto restored = [view = design.get()] { view->restored(); };
    return {std::move(design), std::move(rootLayout), std::move(deleteItem), std::move(import), std::move(restored)};
}
}
