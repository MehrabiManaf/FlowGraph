// SPDX-License-Identifier: GPL-3.0-only
#include "Designer.hpp"
#include "FormChoices.hpp"
#include "FormLayoutView.hpp"
#include "Inspector.hpp"
#include <FlowGraphGLEditor/Icons.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Action.hpp>
#include <GLWidgets/Widgets/Application.hpp>
#include <GLWidgets/Widgets/Button.hpp>
#include <GLWidgets/Widgets/CheckBox.hpp>
#include <GLWidgets/Widgets/CollapsiblePanel.hpp>
#include <GLWidgets/Widgets/ComboBox.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/Docking.hpp>
#include <GLWidgets/Widgets/DragDrop.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/LineEdit.hpp>
#include <GLWidgets/Widgets/ScrollArea.hpp>
#include <GLWidgets/Widgets/SpinBox.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>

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

class EditorSection final : public glw::CollapsiblePanel {
public:
    explicit EditorSection(Props props) : CollapsiblePanel(std::move(props)) { insetContent(); }

    glw::Size leastSize() const override {
        return {content().minimumLayoutSize().width, style().headerHeight};
    }

private:
    void insetContent() { content().setPadding({6, 4, 6, 6}); }
    void onStyleChanged() override {
        CollapsiblePanel::onStyleChanged();
        insetContent();
    }
};

enum class Glyph { Control, Button, Label, LineEdit, CheckBox, LineChart, PieChart, TreeMap, Grid, Horizontal, Vertical };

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
        case Glyph::LineChart: {
            constexpr std::array axes{glw::Point{3, 3}, glw::Point{3, 17}, glw::Point{18, 17}};
            constexpr std::array points{glw::Point{5, 13}, glw::Point{9, 9}, glw::Point{12, 11}, glw::Point{17, 5}};
            painter.drawPolyline(axes, 1.3f, ink);
            painter.drawPolyline(points, 1.7f, accent);
            break;
        }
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

class DesignItem final : public glw::Widget {
public:
    DesignItem(glw::DragData data, std::function<void()> selected, bool handle = true)
        : data_(std::move(data)), selected_(std::move(selected)), handle_(handle) {}
    void setSelected(bool selected) {
        selectedState_ = selected;
        invalidatePaint();
    }
    glw::Size leastSize() const override {
        const auto& child = *children().front();
        auto least = child.leastSize();
        if (handle_) least.width = std::max(least.width, child.desiredSize().width);
        return {least.width + padding().horizontal(), least.height + padding().vertical()};
    }
private:
    void paint(glw::PaintContext& context) override {
        if (!handle_) return;
        const glw::Rect rect{0, 0, size().width, size().height};
        const auto& palette = context.ui.theme.palette;
        if (hovered() || press_) context.painter.fillRoundedRect(rect, 4, press_ ? palette.pressed : palette.hover);
    }
    void onHoverChanged(bool) override { if (handle_) invalidatePaint(); }
    std::optional<glw::platform::Cursor> cursorAt(glw::Point) const override {
        return glw::platform::Cursor::Move;
    }
    void onPreviewMouse(glw::MouseEvent& event) override {
        if (event.type != glw::MouseEventType::Press || event.button != glw::platform::MouseButton::Left) return;
        event.handled = true;
        press_ = event.position;
        if (handle_) invalidatePaint();
        if (selected_) selected_();
    }
    void onMouse(glw::MouseEvent& event) override {
        if (event.type == glw::MouseEventType::Release) {
            press_.reset();
            if (handle_) invalidatePaint();
        }
        if (event.type == glw::MouseEventType::Move && press_ &&
            std::hypot(event.position.x - press_->x, event.position.y - press_->y) > 5.0f && root()) {
            press_.reset();
            if (handle_) invalidatePaint();
            event.handled = root()->startDrag({.data = data_});
        }
    }
    void paintOver(glw::PaintContext& context) override {
        if (selectedState_) context.painter.strokeRoundedRect({0, 0, size().width, size().height}, 4, 2, context.ui.theme.palette.accent);
    }
    glw::DragData data_;
    std::function<void()> selected_;
    std::optional<glw::Point> press_;
    bool selectedState_ = false;
    bool handle_;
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
    std::optional<DropLocation> locationAt(glw::Point point) const {
        const auto* layout = form_.layout(container_);
        if (!layout) return {};
        if (layout->kind == LayoutKind::Grid) {
            for (size_t i = 0; i < children().size(); ++i)
                if (children()[i]->bounds().width > 0 && children()[i]->bounds().height > 0 && children()[i]->bounds().inflated(2).contains(point))
                    return DropLocation{container_, {static_cast<int>(i) / layout->columns, static_cast<int>(i) % layout->columns}};
            return {};
        }
        const auto before = [&](const auto& child) {
            const auto center = child->bounds().center();
            if (layout->kind == LayoutKind::Vertical) return point.y < center.y;
            return rightToLeft() ? point.x > center.x : point.x < center.x;
        };
        const auto index = std::ranges::find_if(children(), before) - children().begin();
        return DropLocation{.container = container_, .index = static_cast<size_t>(index)};
    }
    glw::DropAction onDragOver(const glw::DragEvent& event) override {
        const auto where = locationAt(event.position);
        const auto accept = where ? action(event.data, *where) : glw::DropAction::None;
        const auto target = accept != glw::DropAction::None ? where : std::nullopt;
        if (target_ != target) {
            target_ = target;
            invalidatePaint();
        }
        return accept;
    }
    glw::DropAction onDrop(const glw::DragEvent& event) override {
        const auto where = locationAt(event.position);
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

class ToolPanelScroll final : public glw::ScrollArea {
public:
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
        auto scroll = std::make_unique<glw::ScrollArea>(glw::ScrollArea::Props{
            .horizontal = glw::ScrollBarPolicy::Auto, .fitViewport = true
        });
        auto canvas = makeSurface({});
        canvas_ = canvas.get();
        scroll->setContent(std::move(canvas));
        setCenter(std::move(scroll));

        auto detailsPanel = std::make_unique<ToolPanelScroll>();
        details_ = detailsPanel.get();
        details_->setPadding(glw::Insets::all(8));
        auto& palette = addPanel({.id = "form-palette", .title = tr("Palette"), .content = makePalette(), .closable = false},
                                 center(), glw::DockSide::Start, 0.17f);
        auto inspector = std::make_unique<Inspector>(
            [this](const std::string& id) { select(id); }, [this] { requestDelete(); },
            [this](const glw::DragData& data, const std::string& row, const std::string& parent, Inspector::DropPosition position) {
                return inspectorDestination(data, row, parent, position);
            },
            [this](glw::DragData data, DropLocation where) { postDrop(std::move(data), std::move(where)); });
        inspector_ = inspector.get();
        addPanel({.id = "form-inspector", .title = tr("Inspector"), .content = std::move(inspector), .closable = false},
                 &palette, glw::DockSide::Bottom, 0.48f);
        addPanel({.id = "form-details", .title = tr("Details"), .content = std::move(detailsPanel), .closable = false},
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

    std::shared_ptr<glw::Action> deleteAction() const { return deleteAction_; }
private:
    std::unique_ptr<glw::Widget> makePalette() const {
        auto palette = std::make_unique<glw::Widget>();
        palette->setPadding(glw::Insets::all(6));
        stack(*palette);
        auto& controls = palette->add(std::make_unique<EditorSection>(EditorSection::Props{.title = tr("Controls"), .expanded = true}));
        auto& charts = palette->add(std::make_unique<EditorSection>(EditorSection::Props{.title = tr("Charts"), .expanded = true}));
        auto& layouts = palette->add(std::make_unique<EditorSection>(EditorSection::Props{.title = tr("Layouts"), .expanded = true}));
        for (const auto& type : catalog_) {
            if (type.type == "LineChart")
                addPaletteItem(charts, {paletteDrag, type.type}, tr("Line Chart"), Glyph::LineChart);
            else if (type.type == "PieChart")
                addPaletteItem(charts, {paletteDrag, type.type}, tr("Pie Chart"), Glyph::PieChart);
            else if (type.type == "TreeMap")
                addPaletteItem(charts, {paletteDrag, type.type}, tr("TreeMap"), Glyph::TreeMap);
            else if (type.type == "Label")
                addPaletteItem(controls, {paletteDrag, type.type}, tr("Label"), Glyph::Label);
            else if (type.type == "LineEdit")
                addPaletteItem(controls, {paletteDrag, type.type}, tr("Line Edit"), Glyph::LineEdit);
            else if (type.type == "CheckBox")
                addPaletteItem(controls, {paletteDrag, type.type}, tr("Check Box"), Glyph::CheckBox);
            else
                addPaletteItem(controls, {paletteDrag, type.type}, tr(type.type), type.type == "Button" ? Glyph::Button : Glyph::Control);
        }
        for (const auto& choice : layoutChoices) {
            const auto glyph = choice.value == LayoutKind::Grid ? Glyph::Grid :
                choice.value == LayoutKind::Horizontal ? Glyph::Horizontal : Glyph::Vertical;
            addPaletteItem(layouts, {layoutDrag, choice.key}, tr(choice.label), glyph);
        }
        auto scroll = std::make_unique<ToolPanelScroll>();
        scroll->setContent(std::move(palette));
        return scroll;
    }

    static void addPaletteItem(EditorSection& palette, glw::DragData data, glw::LocalizedText label, Glyph glyph) {
        auto item = std::make_unique<DesignItem>(std::move(data), nullptr);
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
        selection_ = std::move(id);
        for (const auto& [key, item] : items_) item->setSelected(key == selection_);
        for (const auto& [key, surface] : surfaces_) surface->setSelected(key == selection_);
        deleteAction_->setEnabled(!selection_.empty());
        inspector_->selectItem(selection_);
        details_->setContent(details(selection_));
    }

    void requestDelete() {
        if (selection_.empty()) return;
        const auto id = selection_;
        auto candidate = form_;
        const auto* item = form_.find(id);
        const auto removal = candidate.remove(id);
        if (!item || !removal) return;
        const bool bound = callbacks_.hasBindings(*removal);
        const bool containsItems = item->layout() && !item->layout()->items.empty();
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
        body.addRow(tr("Spacing"), std::make_unique<glw::SpinBox>(glw::SpinBox::Props{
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
        } else {
            choiceField(body, tr("Group alignment"), layout.stackAlignment, stackAlignments, [this, id](glw::Alignment value) {
                auto changed = form_;
                changed.layout(id)->stackAlignment = value;
                if (save(std::move(changed))) refreshLater();
            });
        }
        marginFields(propertySection(sections, "Margins"), id, layout.margins);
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

    void marginFields(PropertyGrid& body, const std::string& id, const glw::Insets& margins) {
        const auto edge = [&](glw::LocalizedText label, float glw::Insets::*side) {
            body.addRow(std::move(label), std::make_unique<glw::SpinBox>(glw::SpinBox::Props{
                .value = margins.*side, .minimum = 0, .maximum = FormLayout::maxMargin, .decimals = 1,
                .onChanged = [this, id, side](double value) {
                    auto changed = form_;
                    changed.layout(id)->margins.*side = static_cast<float>(value);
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

    std::unique_ptr<glw::Widget> details(const std::string& id) {
        auto body = std::make_unique<glw::Widget>();
        stack(*body);
        const auto* item = form_.find(id);
        if (!item) {
            layoutFields(*body, {}, form_.root);
            auto& events = propertySection(*body, "Events");
            eventField(events, "Form", "Opened");
            eventField(events, "Form", "HeartBeat");
            events.addRow(tr("HeartBeat Frequency (Hz)"), std::make_unique<glw::SpinBox>(glw::SpinBox::Props{
                .value = form_.heartbeatHz, .minimum = 0, .maximum = Form::maxHeartbeatHz,
                .step = Form::minHeartbeatHz, .decimals = 1,
                .onChanged = [this](double hz) {
                    auto changed = form_;
                    changed.heartbeatHz = hz;
                    save(std::move(changed));
                }
            }));
            return body;
        }
        const auto* control = item->control();
        const auto* type = control ? &findControl(catalog_, control->type) : nullptr;
        auto& identity = propertySection(*body, "Identity");
        identity.addRow(tr("ID"), std::make_unique<glw::Label>(glw::Label::Props{.text = glw::LocalizedText(id), .elide = true}));
        if (type) identity.addRow(tr("Name"), std::make_unique<glw::LineEdit>(glw::LineEdit::Props{
            .text = item->name, .placeholder = glw::LocalizedText(item->displayTitle()),
            .onChanged = [this, id](const std::string& name) {
                auto changed = form_;
                changed.find(id)->name = name;
                if (save(std::move(changed))) inspector_->renameItem(*form_.find(id));
            }
        }));
        const bool caption = control && (control->type == "Button" || control->type == "Label" || control->type == "CheckBox");
        identity.addRow(caption ? tr("Text") : type ? tr("Title") : tr("Name"),
                        std::make_unique<glw::LineEdit>(glw::LineEdit::Props{
            .text = item->title, .onChanged = [this, id, type](const std::string& title) {
                auto changed = form_;
                auto* edited = changed.find(id);
                if (!edited || title == edited->title) return;
                edited->title = title;
                if (!save(std::move(changed))) return;
                inspector_->renameItem(*form_.find(id));
                if (!type) return;
                auto& view = *items_.at(id)->children().front();
                if (type->setTitle) type->setTitle(view, title);
                else refreshLater();
            }
        }));
        slotFields(section(*body, "Slot", false).addContent(std::make_unique<PropertyGrid>()), *item);
        propertySection(*body, "Behavior").addRow(tr("Initially visible"), std::make_unique<glw::CheckBox>(glw::CheckBox::Props{
            .checked = item->placement.visible, .onToggled = [this, id](bool value) {
                auto changed = form_;
                changed.find(id)->placement.visible = value;
                save(std::move(changed));
            }
        }));
        if (type) controlFields(*body, *item, *control, *type);
        else layoutFields(*body, id, *item->layout());
        return body;
    }

    void slotFields(PropertyGrid& body, const FormItem& item) {
        placementField(body, item, tr("Horizontal alignment"), &Placement::horizontal, alignmentChoices);
        placementField(body, item, tr("Vertical alignment"), &Placement::vertical, alignmentChoices);
        placementField(body, item, tr("Width policy"), &Placement::width, sizeChoices);
        placementField(body, item, tr("Height policy"), &Placement::height, sizeChoices);
        if (const auto parentKind = form_.parentLayoutKind(item.id); parentKind == LayoutKind::Grid) {
            spanFields(body, item);
            return;
        }
        auto editor = sizingEditor(item.placement.stretch, [this, id = item.id](float value) {
            auto changed = form_;
            changed.find(id)->placement.stretch = value;
            if (save(std::move(changed))) refreshLater();
        });
        body.addRow(tr("Stack sizing"), std::move(editor.mode));
        body.addRow(tr("Weight"), std::move(editor.weight));
    }

    void eventField(PropertyGrid& body, std::string id, const char* event) {
        body.addRow(tr(event), std::make_unique<glw::Button>(tr("Edit Logic"), [this, id = std::move(id), event] {
            app_.post([this, alive = std::weak_ptr<int>(alive_), id, event] {
                if (!alive.expired()) callbacks_.editEvent(id, event);
            });
        }));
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

    void refreshItemDetails(const std::string& id) {
        app_.post([this, id, alive = std::weak_ptr<int>(alive_)] {
            if (alive.expired()) return;
            refresh();
            if (selection_ == id) select(id);
        });
    }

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
                .decimals = integral ? 0 : 2, .onChanged = [apply, integral](double value) {
                    apply(integral ? fg::Json(static_cast<std::int64_t>(value)) : fg::Json(value));
                }
            }));
        } else {
            const bool color = std::string_view(field.key) == "color";
            const bool values = std::string_view(field.key) == "values";
            const bool key = std::string_view(field.key) == "id";
            auto text = current.asString();
            if (values && current.isArray()) {
                text = current.dump(0);
                text = text.substr(1, text.size() - 2);
            }
            auto editor = std::make_unique<glw::LineEdit>(glw::LineEdit::Props{
                .text = std::move(text), .placeholder = color ? glw::LocalizedText("#RRGGBB") : values ? glw::LocalizedText("1, 2, 3") : glw::LocalizedText{},
                .onChanged = [apply, color, values, key, chartColor](const std::string& text) {
                    if (key) return;
                    if (color && !validColor(text, chartColor)) return;
                    if (values) {
                        fg::Json array;
                        try { array = fg::Json::parse("[" + text + "]"); } catch (const std::exception&) { return; }
                        if (std::ranges::any_of(array.items(), [](const fg::Json& value) { return !value.isNumber() || !std::isfinite(value.asFloat()); })) return;
                        apply(std::move(array));
                    } else apply(text);
                },
                .onSubmit = [apply, key](const std::string& text) { if (key) apply(text); }
            });
            if (color && chartColor)
                editor->setToolTip(tr("Use #RRGGBB or a palette index such as theme:0. Leave empty for automatic color."));
            body.addRow(label, std::move(editor));
        }
    }

    void controlFields(glw::Widget& body, const FormItem& item, const Control& control, const ControlType& type) {
        auto& appearance = propertySection(body, "Appearance");
        auto* axes = type.type == "LineChart" ? &propertySection(body, "Axes") : nullptr;
        const bool hasEvents = std::ranges::any_of(type.events, [](const ControlType::Event& event) { return !event.advanced; });
        auto* events = hasEvents ? &propertySection(body, "Events") : nullptr;
        if (type.type == "LineChart") dataFields(body, item, seriesRows);
        else if (type.type == "PieChart") dataFields(body, item, sliceRows);
        else if (type.type == "TreeMap") dataFields(body, item, tileRows);
        const bool hasAdvanced = std::ranges::any_of(type.properties, &ControlType::Property::advanced) ||
                                 std::ranges::any_of(type.events, &ControlType::Event::advanced);
        auto* advanced = hasAdvanced ? &section(body, "Advanced", false).addContent(std::make_unique<PropertyGrid>()) : nullptr;
        for (const auto& field : type.properties) {
            const std::string_view key = field.key;
            if ((key == "yMin" || key == "yMax") && control.properties["yMode"].asInt() != 1) continue;
            if ((key == "y2Min" || key == "y2Max") && control.properties["y2Mode"].asInt() != 1) continue;
            if (type.type == "Button" && key == "color" && control.properties["appearance"].asInt() != 3) continue;
            const bool decoration = key.starts_with("title") || key.starts_with("legend");
            auto& group = field.advanced ? *advanced : axes && !decoration ? *axes : appearance;
            propertyField(group, field, control.properties[field.key], [this, id = item.id, key = field.key](fg::Json value) {
                auto changed = form_;
                changed.find(id)->control()->properties.set(key, std::move(value));
                if (!save(std::move(changed))) return;
                const std::string_view fieldKey = key;
                if (fieldKey == "appearance" || fieldKey == "yMode" || fieldKey == "y2Mode") refreshItemDetails(id);
                else refreshLater();
            });
        }
        for (const auto& event : type.events) eventField(event.advanced ? *advanced : *events, item.id, event.name);
    }

    void dataFields(glw::Widget& body, const FormItem& item, ChartRows rows) {
        const char* key = rows.key;
        const auto& data = item.control()->properties[key];
        auto& pane = section(body, rows.section);
        auto addRow = std::make_shared<glw::Action>(tr(rows.add), [this, id = item.id, rows] {
            editDataRows(id, rows, std::nullopt);
        });
        addRow->setIcon(fged::gl::studioIcon("add"));
        pane.addAction(std::move(addRow));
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
                if (std::string_view(column) == "id" || std::string_view(column) == "parent") refreshItemDetails(id);
                else refreshLater();
            };
            const auto add = [&](const ControlType::Property& field) {
                propertyField(fields, field, row[field.key],
                    [change, column = field.key](fg::Json value) { change(column, std::move(value)); }, true);
            };
            add({"id", "Key", ""});
            add({"label", "Label", ""});
            if (rows.parent) {
                add({"value", "Value", 1.0, {}, 0, 1e12});
                std::vector<glw::LocalizedText> labels{tr("Root")};
                std::vector<std::string> parents{std::string{}};
                const auto& current = row["parent"].asString();
                const auto& ownId = row["id"].asString();
                std::size_t selected = 0;
                for (const auto& candidate : data.items()) {
                    auto parent = candidate["id"].asString();
                    auto ancestor = parent;
                    for (std::size_t remaining = data.size(); !ancestor.empty() && ancestor != ownId && remaining > 0; --remaining) {
                        const auto match = std::ranges::find_if(data.items(), [&](const fg::Json& other) { return other["id"].asString() == ancestor; });
                        ancestor = match == data.items().end() ? std::string{} : (*match)["parent"].asString();
                    }
                    if (!ancestor.empty()) continue;
                    if (parent == current) selected = parents.size();
                    labels.emplace_back(candidate["label"].asString(parent));
                    parents.push_back(std::move(parent));
                }
                fields.addRow(tr(rows.parent), std::make_unique<glw::ComboBox>(glw::ComboBox::Props{
                    .items = std::move(labels), .current = selected,
                    .onChanged = [change, parents = std::move(parents)](std::size_t index) { change("parent", parents[index]); }
                }));
            } else {
                add({"mode", "Drawing mode", 0, {"Line", "Area", "Steps"}});
                add({"markers", "Markers", true});
                add({"values", "Initial values", ""});
                add({"secondAxis", "Second Y axis", false});
                add({"capacity", "Point limit", 0, {}, 0, 1000000});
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
        app_.post([this, id, alive = std::weak_ptr<int>(alive_)] {
            if (alive.expired()) return;
            refresh();
            if (selection_ == id) select(id);
        });
    }

    std::unique_ptr<glw::Widget> itemView(const FormItem& item) {
        if (const auto* layout = item.layout()) {
            auto surface = makeSurface(item.id);
            surface->setStretch(1);
            fillSurface(*surface, *layout);
            return surface;
        }
        auto handle = std::make_unique<DesignItem>(glw::DragData{formItemDrag, item.id},
            [this, id = item.id] { canvasSelect(id); }, false);
        handle->setSelected(item.id == selection_);
        items_.emplace(item.id, handle.get());
        auto widget = findControl(catalog_, item.control()->type).create(item, {});
        handle->setAlignment(widget->horizontalAlignment(), widget->verticalAlignment());
        handle->setSizePolicy(widget->horizontalSizePolicy(), widget->verticalSizePolicy());
        handle->setStretch(widget->stretch());
        widget->setAlignment(glw::Alignment::Stretch, glw::Alignment::Stretch);
        handle->add(std::move(widget));
        return handle;
    }

    void fillSurface(LayoutSurface& surface, const FormLayout& layout) {
        buildLayout(surface, layout, [this](const FormItem& item) { return itemView(item); });
        if (layout.kind != LayoutKind::Grid && layout.items.empty())
            surface.setMinimumSize({layout.margins.horizontal() + 58, layout.margins.vertical() + 38});
    }

    void refresh() {
        items_.clear();
        surfaces_.clear();
        surfaces_.emplace("", canvas_);
        while (!canvas_->children().empty()) canvas_->removeChild(*canvas_->children().back());
        fillSurface(*canvas_, form_.root);
        for (const auto& [key, surface] : surfaces_) surface->setSelected(key == selection_);
    }

    void refreshStructure() {
        refresh();
        inspector_->refresh(form_, selection_);
    }

    // A field can commit on loss of focus just before the canvas receives that click.
    void refreshLater() {
        app_.post([this, alive = std::weak_ptr<int>(alive_)] { if (!alive.expired()) refresh(); });
    }

    bool save(Form changed) {
        try {
            callbacks_.persist(changed);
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
        if (!source && data.format != paletteDrag && data.format != layoutDrag) return {};
        const auto* target = position == Position::Into ? form_.layout(row) : nullptr;
        DropLocation where{.container = target ? row : parent};
        const bool intoLayout = target != nullptr;
        if (!target) target = form_.layout(parent);
        if (!target) return {};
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
        if (data.format == layoutDrag) {
            const auto kind = std::ranges::find(layoutChoices, data.content, &FormChoice<LayoutKind>::key);
            if (kind == layoutChoices.end()) return;
            prefix = kind->label;
            added.content = FormLayout{.kind = kind->value};
        } else if (data.format == paletteDrag) {
            const auto found = std::ranges::find(catalog_, data.content, &ControlType::type);
            if (found == catalog_.end()) return;
            type = &*found;
            prefix = type->type;
            added.content = Control{type->type};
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
        if (!changed.add(std::move(added), where) || !save(std::move(changed))) return;
        callbacks_.itemAdded(*form_.find(id));
        refreshStructure();
        canvasSelect(id);
    }

    glw::Application& app_;
    Form& form_;
    const ControlCatalog& catalog_;
    DesignerCallbacks callbacks_;
    LayoutSurface* canvas_ = nullptr;
    glw::ScrollArea* details_ = nullptr;
    Inspector* inspector_ = nullptr;
    std::map<std::string, DesignItem*> items_;
    std::map<std::string, LayoutSurface*> surfaces_;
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
    return {std::move(design), std::move(rootLayout), std::move(deleteItem)};
}
}
