// SPDX-License-Identifier: GPL-3.0-only
#include "FormLayoutView.hpp"
#include "FormChoices.hpp"
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <span>

namespace flowgui {
namespace {
class NestedDockFrame final : public glw::Widget {
public:
    explicit NestedDockFrame(std::unique_ptr<glw::Widget> area) {
        setMargin(glw::Insets::all(5));
        setPadding(glw::Insets::all(5));
        setStretch(1);
        add(std::move(area));
    }

private:
    void paint(glw::PaintContext& context) override {
        const auto& palette = context.ui.theme.palette;
        const glw::Rect rect{0.5f, 0.5f, size().width - 1, size().height - 1};
        if (rect.width <= 0 || rect.height <= 0) return;
        context.painter.fillRoundedRect(rect, 5, glw::mix(palette.window, palette.base, 0.45f));
        context.painter.strokeRoundedRect(rect, 5, 1, glw::mix(palette.border, palette.mutedText, 0.25f));
    }
};

std::unique_ptr<glw::Widget> placedItem(const FormItem& item, LayoutKind parent, const ItemView& create) {
    // Preserve the item's slot and inspector order when toggling docking.
    if (toolbarSide(item)) {
        auto placeholder = std::make_unique<glw::Widget>();
        placeholder->setVisible(false);
        return placeholder;
    }
    auto view = create(item);
    const auto& place = item.placement;
    // Embedded forms are containers. Apply the host slot to the whole instance
    // with the same automatic default for a design preview and a live component.
    if (item.control() && item.control()->type == "UserControl") view->setStretch(1);
    // Content-sized controls start at the top of their grid row.
    const auto vertical = parent == LayoutKind::Grid && view->stretch() == 0 ?
        glw::Alignment::Start : view->verticalAlignment();
    const auto alignment = [](glw::SizePolicy policy, const auto& overrideAxis, glw::Alignment normal) {
        return policy == glw::SizePolicy::Expanding ? glw::Alignment::Stretch : overrideAxis.value_or(normal);
    };
    view->setAlignment(alignment(place.width, place.horizontal, view->horizontalAlignment()),
                       alignment(place.height, place.vertical, vertical));
    view->setSizePolicy(place.width == glw::SizePolicy::Automatic ? view->horizontalSizePolicy() : place.width,
                        place.height == glw::SizePolicy::Automatic ? view->verticalSizePolicy() : place.height);
    if ((parent == LayoutKind::Horizontal && place.width != glw::SizePolicy::Automatic) ||
        (parent == LayoutKind::Vertical && place.height != glw::SizePolicy::Automatic)) view->setStretch(0);
    if (parent != LayoutKind::Grid && place.stretch != automaticWeight) view->setStretch(place.stretch);
    // Content sizing normally fixes the axis to its measured extent. For a
    // scrollable axis that extent belongs to the document, not the viewport.
    // Let the parent shrink the viewport, keeping numeric fixed sizes intact.
    if (const auto* layout = item.layout(); layout && layout->scroll) {
        const auto content = [&](bool across, glw::ScrollBarPolicy policy) {
            return policy != glw::ScrollBarPolicy::Never && place.mode(across, parent) == SlotMode::Content;
        };
        const bool x = content(true, layout->scroll->horizontal);
        const bool y = content(false, layout->scroll->vertical);
        if (x || y) {
            view->setSizePolicy(x ? glw::SizePolicy::Maximum : view->horizontalSizePolicy(),
                                y ? glw::SizePolicy::Maximum : view->verticalSizePolicy());
            // StackLayout::leastSize reserves the full hint for non-stretching
            // children. Maximum still caps this slot at its content size.
            if ((x && parent == LayoutKind::Horizontal) || (y && parent == LayoutKind::Vertical))
                view->setStretch(1);
        }
    }
    const auto margin = view->margin();
    view->setMargin({margin.start + place.margin.start, margin.top + place.margin.top,
                     margin.end + place.margin.end, margin.bottom + place.margin.bottom});
    const auto minimum = view->minimumSize(), maximum = view->maximumSize();
    view->setMinimumSize({std::max(minimum.width, place.widthLimits.minimum), std::max(minimum.height, place.heightLimits.minimum)});
    view->setMaximumSize({std::min(maximum.width, place.widthLimits.maximum), std::min(maximum.height, place.heightLimits.maximum)});
    if (place.widthLimits.fixed) view->setFixedWidth(place.widthLimits.fixed);
    if (place.heightLimits.fixed) view->setFixedHeight(place.heightLimits.fixed);
    return view;
}

struct Track {
    float minimum = 0;
    float preferred = 0;
    float weight = 0;
    float maximum = glw::unbounded;
    bool occupied = false;
    bool growing = false;
};

bool grows(const glw::Widget& view, bool columns) {
    const auto policy = columns ? view.horizontalSizePolicy() : view.verticalSizePolicy();
    if (policy == glw::SizePolicy::Fixed || policy == glw::SizePolicy::Maximum) return false;
    if (policy == glw::SizePolicy::Expanding || policy == glw::SizePolicy::MinimumExpanding ||
        policy == glw::SizePolicy::Ignored) return true;
    const auto alignment = columns ? view.horizontalAlignment() : view.verticalAlignment();
    return alignment == glw::Alignment::Stretch && view.stretch() > 0;
}

float total(std::span<const float> sizes, float gap) {
    return sizes.empty() ? 0 : std::accumulate(sizes.begin(), sizes.end(), gap * static_cast<float>(sizes.size() - 1));
}

std::vector<float> lengths(const std::vector<Track>& tracks, float room, float gap) {
    std::vector<float> sizes;
    sizes.reserve(tracks.size());
    double weight = 0, available = room - gap * static_cast<float>(tracks.size() - 1);
    std::vector<std::size_t> flexible;
    for (const auto& track : tracks) {
        const bool weighted = std::isfinite(room) && track.weight > 0;
        if (weighted) flexible.push_back(sizes.size());
        else available -= track.preferred;
        sizes.push_back(weighted ? track.minimum : track.preferred);
        weight += track.weight;
    }
    if (!std::isfinite(room)) return sizes;
    const float extra = room - total(sizes, gap);
    if (extra > 0 && weight > 0) {
        // Freeze only the bounds that cannot be released by redistributing
        // the difference. A large minimum and a small maximum can coexist.
        while (!flexible.empty() && weight > 0) {
            const double unit = available / weight;
            double used = 0;
            for (const auto i : flexible) {
                const auto& track = tracks[i];
                sizes[i] = std::clamp(static_cast<float>(unit * track.weight), track.minimum, track.maximum);
                used += sizes[i];
            }
            const bool shortOfRoom = used > available;
            const auto frozen = std::erase_if(flexible, [&](std::size_t i) {
                const auto& track = tracks[i];
                if (sizes[i] != (shortOfRoom ? track.minimum : track.maximum)) return false;
                available -= sizes[i];
                weight -= track.weight;
                return true;
            });
            if (!frozen) break;
        }
    } else if (extra < 0) {
        float capacity = 0;
        for (std::size_t i = 0; i < tracks.size(); ++i) capacity += sizes[i] - tracks[i].minimum;
        if (capacity > 0) {
            const float fraction = std::min(-extra / capacity, 1.0f);
            for (std::size_t i = 0; i < tracks.size(); ++i)
                sizes[i] -= fraction * (sizes[i] - tracks[i].minimum);
        }
    }
    return sizes;
}

class FormGrid final : public glw::Layout {
public:
    explicit FormGrid(const FormLayout& model)
        : rows_(model.rows), columns_(model.columns), gap_(model.spacing), rowWeights_(model.rowWeights),
          columnWeights_(model.columnWeights), rowSizes_(model.rowSizes), columnSizes_(model.columnSizes), cells_(rows_ * columns_) {
        for (const auto& item : model.items) {
            const auto& place = item.placement;
            const auto anchor = item.cell.row * columns_ + item.cell.column;
            cells_[anchor] = {place.rowSpan, place.columnSpan};
            for (int row = 0; row < place.rowSpan; ++row)
                for (int column = 0; column < place.columnSpan; ++column)
                    if (row || column) cells_[anchor + row * columns_ + column] = {0, 0};
        }
    }

    glw::Size measure(glw::Widget& owner, glw::Size available) override {
        measureNaturally(owner);
        const auto widths = lengths(tracks(owner, true), available.width, gap_);
        if (std::isfinite(available.width)) measureAtWidths(owner, widths);
        return {total(widths, gap_), total(lengths(tracks(owner, false), glw::unbounded, gap_), gap_)};
    }

    glw::Size leastSize(const glw::Widget& owner) const override {
        const auto minimum = [this](const std::vector<Track>& axis) {
            return std::accumulate(axis.begin(), axis.end(), gap_ * static_cast<float>(axis.size() - 1),
                [](float sum, const Track& track) { return sum + track.minimum; });
        };
        return {minimum(tracks(owner, true)), minimum(tracks(owner, false))};
    }

    void arrange(glw::Widget& owner, const glw::Rect& content) override {
        measureNaturally(owner);
        const auto widths = lengths(tracks(owner, true), content.width, gap_);
        measureAtWidths(owner, widths);
        const auto heights = lengths(tracks(owner, false), content.height, gap_);
        const bool rtl = owner.rightToLeft();
        float y = content.top();
        for (int row = 0; row < rows_; ++row) {
            float x = rtl ? content.right() : content.left();
            for (int column = 0; column < columns_; ++column) {
                const auto index = row * columns_ + column;
                const auto& cell = cells_[index];
                const float width = total(std::span(widths).subspan(column, cell.columns), gap_);
                const float height = total(std::span(heights).subspan(row, cell.rows), gap_);
                owner.children()[index]->arrange({rtl ? x - width : x, y, width, height});
                x += (rtl ? -1 : 1) * (widths[column] + gap_);
            }
            y += heights[row] + gap_;
        }
    }

private:
    template<class Measure>
    void measureItems(glw::Widget& owner, Measure measure) const {
        for (std::size_t i = 0; i < owner.children().size(); ++i) {
            const auto& children = owner.children()[i]->children();
            if (!children.empty() && children.front()->visible()) measure(*children.front(), i);
        }
    }

    void measureNaturally(glw::Widget& owner) const {
        measureItems(owner, [](glw::Widget& view, std::size_t) { view.measure({glw::unbounded, glw::unbounded}); });
    }

    void measureAtWidths(glw::Widget& owner, const std::vector<float>& widths) const {
        measureItems(owner, [&](glw::Widget& view, std::size_t index) {
            const auto width = total(std::span(widths).subspan(index % columns_, cells_[index].columns), gap_);
            view.measure({std::max(0.0f, width - view.margin().horizontal()), glw::unbounded});
        });
    }

    std::vector<Track> tracks(const glw::Widget& owner, bool columns) const {
        std::vector<Track> result(columns ? columns_ : rows_);
        const auto& weights = columns ? columnWeights_ : rowWeights_;
        const auto& sizes = columns ? columnSizes_ : rowSizes_;
        struct Spanning { std::size_t first, count; float minimum, preferred; };
        std::vector<Spanning> spans;
        for (std::size_t i = 0; i < owner.children().size(); ++i) {
            const auto& children = owner.children()[i]->children();
            if (children.empty() || !children.front()->visible()) continue;
            const auto& view = *children.front();
            const auto first = columns ? i % columns_ : i / columns_;
            const int count = columns ? cells_[i].columns : cells_[i].rows;
            const auto minimum = view.minimumLayoutSize();
            const auto hint = view.sizeHint();
            const auto margin = view.margin();
            const float least = columns ? minimum.width + margin.horizontal() : minimum.height + margin.vertical();
            const float preferred = columns ? hint.width + margin.horizontal() : hint.height + margin.vertical();
            if (count == 1) {
                result[first].minimum = std::max(result[first].minimum, least);
                result[first].preferred = std::max(result[first].preferred, preferred);
            } else spans.push_back({first, static_cast<std::size_t>(count), least, preferred});
            for (int offset = 0; offset < count; ++offset) {
                auto& track = result[first + offset];
                track.growing |= grows(view, columns);
                track.occupied = true;
            }
        }
        for (std::size_t i = 0; i < result.size(); ++i) {
            auto& track = result[i];
            if (const auto fixed = trackWeight(sizes, i); fixed >= 0) {
                track.minimum = track.preferred = fixed;
                continue;
            }
            if (!track.occupied) track.minimum = columns ? 100.0f : 60.0f;
            track.preferred = std::max(track.preferred, track.minimum);
            track.weight = trackWeight(weights, i);
            if (track.weight == automaticWeight) track.weight = track.growing || !track.occupied ? 1.0f : 0.0f;
        }
        for (const auto& span : spans) {
            const auto expand = [&](float required, float Track::*field) {
                float available = gap_ * static_cast<float>(span.count - 1);
                int adjustable = 0;
                for (std::size_t i = span.first; i < span.first + span.count; ++i) {
                    available += result[i].*field;
                    if (trackWeight(sizes, i) < 0) ++adjustable;
                }
                if (required <= available || adjustable == 0) return;
                const float share = (required - available) / adjustable;
                for (std::size_t i = span.first; i < span.first + span.count; ++i)
                    if (trackWeight(sizes, i) < 0) result[i].*field += share;
            };
            expand(span.minimum, &Track::minimum);
            for (std::size_t i = span.first; i < span.first + span.count; ++i)
                result[i].preferred = std::max(result[i].preferred, result[i].minimum);
            expand(span.preferred, &Track::preferred);
        }
        return result;
    }

    int rows_, columns_;
    float gap_;
    std::vector<float> rowWeights_, columnWeights_;
    std::vector<float> rowSizes_, columnSizes_;
    struct Span { int rows = 1, columns = 1; };
    std::vector<Span> cells_;
};

class FormStack final : public glw::StackLayout {
public:
    FormStack(glw::Orientation axis, const FormLayout& model) : StackLayout(axis, model.spacing), alignment_(model.stackAlignment) {
        weights_.reserve(model.items.size());
        for (const auto& item : model.items) weights_.push_back(item.placement.stretch);
    }

    void arrange(glw::Widget& owner, const glw::Rect& content) override {
        const bool vertical = orientation() == glw::Orientation::Vertical;
        const bool rtl = owner.rightToLeft();
        const auto along = [vertical](glw::Size size) { return vertical ? size.height : size.width; };
        measure(owner, content.size());
        std::vector<Track> tracks;
        std::vector<glw::Widget*> children;
        for (std::size_t i = 0; i < owner.children().size(); ++i) {
            auto& view = *owner.children()[i];
            if (!view.visible()) continue;
            const auto margin = view.margin();
            const float inset = vertical ? margin.vertical() : margin.horizontal();
            const float minimum = along(view.minimumLayoutSize()) + inset;
            const float maximum = std::max(minimum, along(view.maximumLayoutSize(content.size())) + inset);
            tracks.push_back({.minimum = minimum, .preferred = std::clamp(along(view.sizeHint()) + inset, minimum, maximum),
                              .weight = weight(view, trackWeight(weights_, i), vertical), .maximum = maximum});
            children.push_back(&view);
        }
        if (children.empty()) return;
        const float room = along(content.size());
        const auto sizes = lengths(tracks, room, spacing());
        const float spare = std::max(0.0f, room - total(sizes, spacing()));
        float offset = alignment_ == glw::Alignment::Center ? spare / 2 : alignment_ == glw::Alignment::End ? spare : 0;
        for (std::size_t i = 0; i < children.size(); ++i) {
            const float length = sizes[i];
            const auto cell = vertical ? glw::Rect{content.left(), content.top() + offset, content.width, length} :
                glw::Rect{rtl ? content.right() - offset - length : content.left() + offset, content.top(), length, content.height};
            glw::arrangeInCell(*children[i], cell, rtl);
            offset += length + spacing();
        }
    }

private:
    static float weight(const glw::Widget& view, float configured, bool vertical) {
        const auto policy = vertical ? view.verticalSizePolicy() : view.horizontalSizePolicy();
        if (policy == glw::SizePolicy::Fixed || policy == glw::SizePolicy::Maximum) return 0.0f;
        if (configured != automaticWeight) return configured;
        if (policy == glw::SizePolicy::Expanding || policy == glw::SizePolicy::MinimumExpanding ||
            policy == glw::SizePolicy::Ignored) return std::max(1.0f, view.stretch());
        return view.stretch();
    }
    std::vector<float> weights_;
    glw::Alignment alignment_;
};

void buildGrid(glw::Widget& owner, const FormLayout& layout, const ItemView& create) {
    std::vector<const FormItem*> cells(size_t(layout.rows * layout.columns));
    for (const auto& item : layout.items)
        cells[size_t(item.cell.row * layout.columns + item.cell.column)] = &item;
    for (const auto* item : cells) {
        auto slot = std::make_unique<glw::Widget>();
        if (item && (!layout.rowSizes.empty() || !layout.columnSizes.empty() || item->placement.rowSpan > 1 || item->placement.columnSpan > 1))
            slot->setClipsChildren(true);
        if (item) slot->add(placedItem(*item, layout.kind, create));
        owner.add(std::move(slot));
    }
    owner.setMinimumSize({});
    owner.setLayout(std::make_unique<FormGrid>(layout));
}

}

std::optional<glw::DockSide> toolbarSide(const FormItem& item) {
    const auto* bar = item.control();
    if (!bar || bar->type != "ToolBar" || !bar->properties["docked"].asBool()) return {};
    const auto key = bar->properties["side"].asString();
    for (const auto& side : dockSides) if (key == side.key) return side.value;
    return bar->properties["vertical"].asBool() ? glw::DockSide::Start : glw::DockSide::Top;
}

bool hasDockPanels(const FormLayout& layout) {
    return !layout.docks.empty() || std::ranges::any_of(layout.items, [](const FormItem& item) {
        return toolbarSide(item).has_value();
    });
}

void buildLayout(glw::Widget& owner, const FormLayout& layout, const ItemView& create) {
    owner.setPadding(layout.margins);
    if (layout.kind == LayoutKind::Overlay) {
        // Widget's default layout aligns every child in the same content rectangle.
        for (const auto& item : layout.items) owner.add(placedItem(item, layout.kind, create));
        return;
    }
    if (layout.kind == LayoutKind::Grid) {
        buildGrid(owner, layout, create);
        return;
    }
    owner.setMinimumSize({});
    const auto axis = layout.kind == LayoutKind::Horizontal ? glw::Orientation::Horizontal : glw::Orientation::Vertical;
    owner.setLayout(std::make_unique<FormStack>(axis, layout));
    for (const auto& item : layout.items) owner.add(placedItem(item, layout.kind, create));
}

std::unique_ptr<glw::ScrollArea> makeScrollArea(ScrollSettings settings, std::unique_ptr<glw::Widget> content) {
    auto scroll = std::make_unique<glw::ScrollArea>(glw::ScrollArea::Props{
        .horizontal = settings.horizontal, .vertical = settings.vertical});
    scroll->setStretch(1);
    scroll->setContent(std::move(content));
    return scroll;
}

std::unique_ptr<glw::Widget> frameNestedDockArea(std::unique_ptr<glw::Widget> area) {
    return std::make_unique<NestedDockFrame>(std::move(area));
}

FormSplitter::FormSplitter(const FormLayout& layout, const ItemView& create)
    : Splitter(Props{.orientation = layout.splitVertically ? glw::Orientation::Vertical : glw::Orientation::Horizontal}) {
    setStretch(1);
    for (const auto& item : layout.items) {
        auto pane = create(item);
        pane->setSizePolicy(glw::SizePolicy::Expanding, glw::SizePolicy::Expanding);
        pane->setMinimumSize({40, 32});
        pane->setClipsChildren(true);
        pane->setStretch(item.placement.stretch > 0 ? item.placement.stretch : 1);
        add(std::move(pane));
    }
}

void FormSplitter::equalize() {
    for (const auto& pane : children()) pane->setStretch(1);
}

std::vector<float> FormSplitter::weights() const {
    std::vector<float> weights;
    float total = 0;
    for (const auto& pane : children()) total += pane->stretch();
    if (total > 0)
        for (const auto& pane : children()) weights.push_back(100 * pane->stretch() / total);
    return weights;
}

void FormSplitter::onMouse(glw::MouseEvent& event) {
    using glw::MouseEventType;
    if (event.type == MouseEventType::Press && event.button == glw::platform::MouseButton::Left) {
        before_ = weights();
        if (event.clicks == 2) {
            for (size_t i = 0; i < handles().size(); ++i) {
                if (!handles()[i].contains(event.position)) continue;
                std::vector<glw::Widget*> shown;
                for (const auto& pane : children()) if (pane->visible()) shown.push_back(pane.get());
                if (i + 1 >= shown.size()) break;
                const auto average = (shown[i]->stretch() + shown[i + 1]->stretch()) / 2;
                shown[i]->setStretch(average);
                shown[i + 1]->setStretch(average);
                event.handled = true;
                break;
            }
        }
    }
    if (!event.handled) Splitter::onMouse(event);
    if ((event.type == MouseEventType::Release || (event.type == MouseEventType::Press && event.clicks == 2)) && !before_.empty()) {
        const auto previous = std::exchange(before_, {});
        if (resized_ && previous != weights()) resized_();
    }
}

FormGroupBox::FormGroupBox(const std::string& title, std::unique_ptr<glw::Widget> body, bool showTitle) {
    setPadding(glw::Insets::all(8));
    setStretch(1);
    setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical, 4.0f));
    add(std::make_unique<glw::Label>(glw::Label::Props{.text = glw::LocalizedText(title), .elide = true})).setVisible(showTitle);
    body->setStretch(1);
    add(std::move(body));
}

void FormGroupBox::setTitle(std::string title) {
    static_cast<glw::Label&>(*children().front()).setText(glw::LocalizedText(std::move(title)));
}

void FormGroupBox::paint(glw::PaintContext& context) {
    if (size().width > 2 && size().height > 2)
        context.painter.strokeRoundedRect({0.5f, 0.5f, size().width - 1, size().height - 1}, 5, 1, context.ui.theme.palette.border);
}

FormTabView::FormTabView(const FormLayout& layout, const ItemView& create)
    : TabView(Props{.closable = false, .movable = false}) {
    setStretch(1);
    setMinimumSize({130, 100});
    for (const auto& page : layout.items) {
        keys_.push_back(page.id);
        addTab(glw::LocalizedText(page.title), create(page));
    }
    if (count()) setCurrent(0);
    selectKey(layout.initialTab);
}

std::string FormTabView::activeKey() const {
    const auto index = current();
    return index ? keys_[*index] : std::string{};
}

void FormTabView::selectKey(std::string_view key) {
    const auto found = std::ranges::find(keys_, key);
    if (found == keys_.end()) return;
    selecting_ = true;
    setCurrent(static_cast<std::size_t>(found - keys_.begin()));
    selecting_ = false;
}

void FormTabView::setOnUserTabChanged(std::function<void(std::string)> changed) {
    setOnCurrentChanged([this, changed = std::move(changed)](std::optional<std::size_t>) {
        if (!selecting_) changed(activeKey());
    });
}

FormDockArea::FormDockArea() {
    setOnPanelClosed([this](glw::DockPanel panel) {
        auto id = panel.id;
        closed_.insert_or_assign(std::move(id), std::move(panel));
    });
}

FormDockArea::~FormDockArea() { setOnPanelClosed({}); }

void FormDockArea::addDock(const FormItem& item, std::unique_ptr<glw::Widget> content) {
    DockPlacement placement;
    if (auto side = toolbarSide(item)) {
        auto& bar = dynamic_cast<FormToolBar&>(*content);
        bar.setWrapping(true);
        bar.setVisible(true); // The panel owns visibility, including when it is reopened.
        bar.setPanelVisible = [this, id = item.id](bool visible) { setDockVisible(id, visible); };
        placement = {*side, 0.05f, false, item.control()->properties["hideTab"].asBool(true)};
    } else placement = *item.dock;
    placements_.emplace(item.id, placement);
    glw::DockPanel panel{.id = item.id, .title = glw::LocalizedText(item.displayTitle()), .content = std::move(content),
                         .closable = placement.closable};
    if (item.placement.visible)
        addPanel(std::move(panel), nullptr, placement.side, placement.share).setTabBarHidden(placement.tabBarHidden);
    else closed_.emplace(item.id, std::move(panel));
}

void FormDockArea::setDockVisible(const std::string& id, bool visible) {
    if (!visible) {
        closePanel(id);
        return;
    }
    auto entry = closed_.extract(id);
    if (entry.empty()) return;
    if (hasRememberedPlacement(id)) reopenPanel(std::move(entry.mapped()));
    else {
        const auto& placement = placements_.at(id);
        addPanel(std::move(entry.mapped()), nullptr, placement.side, placement.share).setTabBarHidden(placement.tabBarHidden);
    }
}

void FormDockArea::setDockTitle(const std::string& id, glw::LocalizedText title) {
    if (auto it = closed_.find(id); it != closed_.end()) it->second.title = std::move(title);
    else renamePanel(id, id, std::move(title));
}

void FormDockArea::activateDock(const std::string& id) {
    setDockVisible(id, true);
    if (auto* tabs = tabsOf(id)) tabs->setActive(*tabs->indexOf(id));
}

}
