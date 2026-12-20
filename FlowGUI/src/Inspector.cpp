// SPDX-License-Identifier: GPL-3.0-only
#include "Inspector.hpp"
#include "DesignerSearch.hpp"
#include "FormChoices.hpp"
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/DragDrop.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace flowgui {
namespace {
class ItemCell final : public glw::Widget {
public:
    explicit ItemCell(std::function<void(glw::TreeNode, int)> select) : select_(std::move(select)) {
        setPadding({4, 0, 12, 0});
        label_ = &add(std::make_unique<glw::Label>(glw::Label::Props{.elide = true}));
        label_->setAlignment(glw::Alignment::Start, glw::Alignment::Center);
    }

    void bind(glw::TreeNode node, const std::string& id, glw::LocalizedText text) {
        if (node_ != node || id_ != id) press_.reset();
        node_ = node;
        id_ = id;
        label_->setText(std::move(text));
    }

private:
    void onMouse(glw::MouseEvent& event) override {
        using glw::MouseEventType;
        if (event.button != glw::platform::MouseButton::Left || id_.empty()) return;
        if (event.type == MouseEventType::Press) {
            press_ = event.position;
            event.handled = true;
            select_(node_, event.clicks);
        } else if (event.type == MouseEventType::Release) {
            press_.reset();
        } else if (event.type == MouseEventType::Move && press_ && root() &&
                   std::hypot(event.position.x - press_->x, event.position.y - press_->y) > 5.0f) {
            press_.reset();
            event.handled = root()->startDrag({.data = {formItemDrag, id_}});
        }
    }

    std::function<void(glw::TreeNode, int)> select_;
    glw::Label* label_;
    glw::TreeNode node_{};
    std::string id_;
    std::optional<glw::Point> press_;
};

class InspectorDelegate final : public glw::TreeDelegate {
public:
    using Bind = std::function<void(ItemCell&, glw::TreeNode)>;
    InspectorDelegate(Bind bind, std::function<void(glw::TreeNode, int)> select)
        : bind_(std::move(bind)), select_(std::move(select)) {}

    std::unique_ptr<glw::Widget> makeCell(std::size_t) override { return std::make_unique<ItemCell>(select_); }
    void bindCell(glw::Widget& cell, glw::TreeNode node, std::size_t) override { bind_(static_cast<ItemCell&>(cell), node); }

private:
    Bind bind_;
    std::function<void(glw::TreeNode, int)> select_;
};
}

class Inspector::Model final : public glw::TreeModel {
public:
    Model(const Form& form, const std::unordered_set<std::string>* shown) {
        const auto root = append({}, glw::tr("Root Layout"), {}, 0, form.root.kind);
        addChildren(root, form.root, shown);
    }

    std::size_t childCount(std::optional<glw::TreeNode> parent) const override {
        return parent ? entry(*parent).children.size() : 1;
    }
    glw::TreeNode child(std::optional<glw::TreeNode> parent, std::size_t index) const override {
        return parent ? entry(*parent).children[index] : glw::TreeNode{1};
    }
    std::optional<glw::TreeNode> parent(glw::TreeNode node) const override { return entry(node).parent; }

    glw::LocalizedText text(glw::TreeNode node) const { return entry(node).text; }
    const std::string& id(glw::TreeNode node) const { return entry(node).id; }
    std::optional<LayoutKind> layoutKind(glw::TreeNode node) const { return entry(node).layoutKind; }
    std::optional<glw::TreeNode> find(const std::string& id) const {
        const auto found = index_.find(id);
        return found == index_.end() ? std::nullopt : std::optional{found->second};
    }
    void rename(const FormItem& item) {
        if (const auto node = find(item.id)) {
            auto& row = entries_[node->id - 1];
            row.text = itemText(item);
            notifyChanged(row.parent, row.position, 1);
        }
    }
    const auto& items() const { return index_; }

private:
    struct Entry {
        std::string id;
        glw::LocalizedText text;
        std::optional<glw::TreeNode> parent;
        std::size_t position;
        std::optional<LayoutKind> layoutKind;
        std::vector<glw::TreeNode> children;
    };

    const Entry& entry(glw::TreeNode node) const { return entries_[node.id - 1]; }
    static glw::LocalizedText itemText(const FormItem& item) {
        return glw::LocalizedText(item.displayTitle().empty() ? item.id : item.displayTitle());
    }
    glw::TreeNode append(const std::string& id, glw::LocalizedText text, std::optional<glw::TreeNode> parent, std::size_t position,
                         std::optional<LayoutKind> layoutKind) {
        const glw::TreeNode node{entries_.size() + 1};
        entries_.push_back({id, std::move(text), parent, position, layoutKind, {}});
        index_.emplace(id, node);
        return node;
    }
    void addChildren(glw::TreeNode parent, const FormLayout& layout, const std::unordered_set<std::string>* shown) {
        std::vector<const FormItem*> items;
        items.reserve(layout.items.size());
        for (const auto& item : layout.items) items.push_back(&item);
        if (layout.kind == LayoutKind::Grid)
            std::ranges::sort(items, {}, [](const FormItem* item) { return std::pair{item->cell.row, item->cell.column}; });
        for (const auto& dock : layout.docks) items.push_back(&dock);
        for (std::size_t index = 0; index < items.size(); ++index) {
            const auto& item = *items[index];
            if (shown && !shown->contains(item.id)) continue;
            const auto* nested = item.layout();
            const auto node = append(item.id, itemText(item), parent, entries_[parent.id - 1].children.size(), nested ? std::optional{nested->kind} : std::nullopt);
            entries_[parent.id - 1].children.push_back(node);
            if (nested) addChildren(node, *nested, shown);
        }
    }

    std::vector<Entry> entries_;
    std::unordered_map<std::string, glw::TreeNode> index_;
};

Inspector::Inspector(std::function<void(const std::string&)> selected, std::function<void()> remove,
                     Destination destination, Drop drop)
    : remove_(std::move(remove)), destination_(std::move(destination)), drop_(std::move(drop)) {
    setPadding(glw::Insets::all(6));
    setHeaderVisible(false);
    setDelegate(std::make_unique<InspectorDelegate>(
        [this](ItemCell& cell, glw::TreeNode node) { cell.bind(node, model_->id(node), model_->text(node)); },
        [this](glw::TreeNode node, int clicks) {
            list().focus();
            setCurrent(node);
            if (clicks == 2 && model_->hasChildren(node)) setExpanded(node, !isExpanded(node));
        }));
    setOnCurrentChanged([this, selected = std::move(selected)](std::optional<glw::TreeNode> current) {
        if (!updating_ && current) selected(model_->id(*current));
    });
}

void Inspector::refresh(const Form& form, const std::string& selected, const std::string& filter) {
    dropHighlight_.reset();
    if (model_ && !filtering_) {
        collapsed_.clear();
        for (const auto& [id, node] : model_->items())
            if (model_->hasChildren(node) && !isExpanded(node)) collapsed_.insert(id);
    }
    const auto query = searchKey(filter);
    filtering_ = !query.empty();
    std::unordered_set<std::string> shown;
    if (filtering_) {
        const auto matches = [&](std::string_view text) { return searchKey(text).find(query) != std::string::npos; };
        const auto collect = [&](auto&& self, const FormItem& item) -> bool {
            bool keep = matches(item.id) || matches(item.title) || matches(item.name);
            const auto label = [&](const char* name) { return matches(name) || matches(translate(glw::tr(name))); };
            if (const auto* control = item.control()) {
                const auto& type = findControl(standardControls(), control->type);
                keep |= matches(control->type) || (type.targetLabel && label(type.targetLabel));
                if (control->type == "LineEdit" && control->properties["search"].asBool()) keep |= label("Search Field");
            } else {
                const auto& layout = *item.layout();
                if (item.dock) keep |= label("Dock Widget");
                if (layout.groupBox) keep |= label("Group Box");
                if (layout.kind == LayoutKind::Tabs && !layout.showTabs) keep |= label("Stacked Widget");
                if (layout.panelExpanded) keep |= label("Collapsible Panel");
                if (layout.scroll) keep |= label("Scroll Area");
                for (const auto& choice : layoutChoices) if (choice.value == layout.kind) keep |= label(choice.label);
                for (const auto& choice : pageLayouts) if (choice.value == layout.kind) keep |= label(choice.label);
                for (const auto& child : layout.items) keep |= self(self, child);
                for (const auto& dock : layout.docks) keep |= self(self, dock);
            }
            if (keep) shown.insert(item.id);
            return keep;
        };
        for (const auto& item : form.root.items) collect(collect, item);
        for (const auto& dock : form.root.docks) collect(collect, dock);
    }
    updating_ = true;
    model_ = std::make_shared<Model>(form, filtering_ ? &shown : nullptr);
    setModel(model_);
    setColumnSizing(0, glw::ColumnSizing::Stretch);
    expandAll();
    if (!filtering_) {
        for (const auto& id : collapsed_)
            if (const auto node = model_->find(id)) setExpanded(*node, false);
    }
    if (const auto node = model_->find(selected)) reveal(*node);
    updating_ = false;
}

void Inspector::selectItem(const std::string& id) {
    if (id.starts_with("Action.")) {
        list().setCurrent(std::nullopt);
        return;
    }
    const auto node = model_->find(id);
    if (!node || current() == node) return;
    updating_ = true;
    reveal(*node);
    updating_ = false;
}

void Inspector::renameItem(const FormItem& item) { model_->rename(item); }

glw::Size Inspector::leastSize() const {
    const auto size = TreeView::leastSize();
    const auto& appearance = style();
    return {std::max(size.width, appearance.columnWidth + 2 * appearance.inset + padding().horizontal()),
            std::max(size.height, 2 * appearance.rowHeight + padding().vertical())};
}

void Inspector::onPreviewKey(glw::KeyEvent& event) {
    if (event.pressed && event.key == glw::platform::Key::Delete &&
        event.modifiers == glw::platform::KeyModifiers::None) {
        event.handled = true;
        remove_();
        return;
    }
    TreeView::onPreviewKey(event);
}

std::optional<glw::TreeNode> Inspector::dropRow(glw::Point point) const {
    if (!model_) return {};
    const auto local = list().mapFromRoot(mapToRoot(point));
    if (!list().viewport().contains(local)) return {};
    if (const auto index = list().itemAt(local); index && *index < shownCount()) return shownNode(*index);
    return model_->find({});
}

std::optional<glw::Rect> Inspector::rowRect(glw::TreeNode row) const {
    const auto index = shownIndexOf(row);
    return index ? list().itemRect(*index) : std::nullopt;
}

Inspector::DropTarget Inspector::dropTarget(glw::TreeNode row, const glw::DragEvent& event) const {
    DropTarget target{row};
    if (event.data.format != formItemDrag || model_->id(row).empty()) return target;
    const auto rect = rowRect(row);
    if (!rect || rect->height <= 0) return target;
    const float y = list().mapFromRoot(mapToRoot(event.position)).y;
    const float fraction = (y - rect->top()) / rect->height;
    const float edge = model_->layoutKind(row) ? 0.25f : 0.5f;
    if (fraction < edge) target.position = DropPosition::Before;
    else if (fraction >= 1 - edge) target.position = DropPosition::After;
    return target;
}

std::optional<DropLocation> Inspector::dropLocation(DropTarget target, const glw::DragData& data) const {
    const auto parent = parentOf(target.row);
    return destination_(data, model_->id(target.row), parent ? model_->id(*parent) : std::string{}, target.position);
}

glw::DropAction Inspector::onDragOver(const glw::DragEvent& event) {
    std::optional<DropTarget> target;
    if (const auto row = dropRow(event.position)) {
        const auto over = dropTarget(*row, event);
        if (dropLocation(over, event.data)) target = over;
    }
    if (dropHighlight_ != target) {
        dropHighlight_ = target;
        invalidatePaint();
    }
    return target ? (event.data.format == formItemDrag ? glw::DropAction::Move : glw::DropAction::Copy) : glw::DropAction::None;
}

glw::DropAction Inspector::onDrop(const glw::DragEvent& event) {
    if (const auto row = dropRow(event.position)) {
        if (auto where = dropLocation(dropTarget(*row, event), event.data)) {
            drop_(event.data, std::move(*where));
            return event.data.format == formItemDrag ? glw::DropAction::Move : glw::DropAction::Copy;
        }
    }
    return glw::DropAction::None;
}

void Inspector::onDragLeave() {
    dropHighlight_.reset();
    invalidatePaint();
}

void Inspector::paintOver(glw::PaintContext& context) {
    if (!dropHighlight_) return;
    const auto row = rowRect(dropHighlight_->row);
    if (!row) return;
    auto outline = row->intersected(list().viewport()).inflated(-1);
    const auto origin = mapFromRoot(list().mapToRoot({outline.x, outline.y}));
    outline.x = origin.x;
    outline.y = origin.y;
    if (outline.width <= 0 || outline.height <= 0) return;
    const auto accent = context.ui.theme.palette.accent;
    const auto parent = parentOf(dropHighlight_->row);
    if (dropHighlight_->position == DropPosition::Into || (parent && model_->layoutKind(*parent) == LayoutKind::Grid)) {
        context.painter.strokeRoundedRect(outline, 3, 1.5f, accent);
    } else {
        const float y = dropHighlight_->position == DropPosition::Before ? outline.top() : outline.bottom();
        context.painter.drawLine({outline.left(), y}, {outline.right(), y}, 2, accent);
    }
}
}
