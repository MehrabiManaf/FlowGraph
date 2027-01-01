// SPDX-License-Identifier: GPL-3.0-only
#include "ControlSupport.hpp"
#include "ControlColors.hpp"
#include "ControlFont.hpp"
#include "ControlText.hpp"
#include "InitialText.hpp"
#include "ItemRow.hpp"
#include <cmath>
#include "Utf8.hpp"
#include "FormLayoutView.hpp"
#include <GLWidgets/Widgets/ComboBox.hpp>
#include <GLWidgets/Widgets/SpinBox.hpp>
#include <GLWidgets/Widgets/ProgressBar.hpp>
#include <GLWidgets/Widgets/RadioButton.hpp>
#include <GLWidgets/Widgets/Slider.hpp>
#include <GLWidgets/Widgets/TableView.hpp>
#include <GLWidgets/Widgets/TextEdit.hpp>
#include <GLWidgets/Widgets/TreeView.hpp>
#include <set>

namespace flowgui::controls {
void ItemContext::remember(const std::string& id, const std::string& type, std::string_view event, const fg::Value& value) {
    if (type == "LineEdit" && event == "Text Changed")
        edits[id].properties.set("text", value.str());
    else if (type == "CheckBox" && event == "Toggled")
        edits[id].properties.set("checked", value.toBool());
    else if ((type == "SpinBox" || type == "Slider") && event == "Value Changed")
        edits[id].properties.set("value", value.toFloat());
    else if (type == "ComboBox" && event == "Selection Changed")
        edits[id].properties.set("selected", value.str());
}

void ItemContext::restore(FormItem& target) const {
    auto found = edits.find(target.id);
    if (found == edits.end()) return;
    auto& control = *target.control();
    if (control.type == "TextEdit") {
        std::erase_if(control.properties.members(), [](const auto& member) { return member.first == "textStyles"; });
        control.rangeFonts = found->second.rangeFonts;
    }
    for (const auto& [field, value] : found->second.properties.members()) control.properties.set(field, value);
}

namespace {
struct NamedItem {
    std::string key, label;
};
using NamedItems = std::vector<NamedItem>;

NamedItems namedItems(const fg::Json& rows) {
    NamedItems items;
    std::set<std::string> keys;
    for (const auto& row : rows.items()) {
        auto key = row["id"].asString();
        if (key.empty() || !keys.insert(key).second) continue;
        items.push_back({key, row["label"].asString(key)});
    }
    return items;
}

NamedItems makeNamedItems(std::vector<std::string> labels, std::vector<std::string> keys) {
    if (!keys.empty() && labels.size() != keys.size())
        throw fg::ScriptError("Supply one key per label, or leave Keys empty.");
    NamedItems items;
    items.reserve(labels.size());
    std::set<std::string> seen;
    for (std::size_t i = 0; i < labels.size(); ++i) {
        auto key = keys.empty() ? std::to_string(i + 1) : std::move(keys[i]);
        if (key.empty() || !seen.insert(key).second) throw fg::ScriptError("Item keys must be nonempty and unique.");
        items.push_back({std::move(key), std::move(labels[i])});
    }
    return items;
}

std::optional<std::size_t> namedIndex(const NamedItems& items, std::string_view key) {
    const auto found = std::ranges::find(items, key, &NamedItem::key);
    return found == items.end() ? std::nullopt : std::optional{static_cast<std::size_t>(found - items.begin())};
}

std::vector<glw::LocalizedText> itemLabels(const NamedItems& items) {
    std::vector<glw::LocalizedText> labels;
    labels.reserve(items.size());
    for (const auto& item : items) labels.emplace_back(item.label);
    return labels;
}

void configureField(glw::Widget& field, const ControlSettings& settings) {
    field.setEnabled(settings["enabled"].asBool(true));
    field.setToolTip(glw::LocalizedText(settings["tooltip"].asString()));
}

class ProgrammaticChange {
public:
    explicit ProgrammaticChange(bool& active) : active_(active), wasActive_(std::exchange(active, true)) {}
    ~ProgrammaticChange() { active_ = wasActive_; }
private:
    bool& active_;
    bool wasActive_;
};

class FormComboBox final : public glw::ComboBox {
public:
    FormComboBox(const FormItem& item, const FormEvent& fire) {
        const ControlSettings settings(item);
        configureField(*this, settings);
        setMinimumSize({112, 0});
        setSearchable(settings["searchable"].asBool(), glw::tr("Search"));
        replace(namedItems(settings["items"]));
        selectKey(settings["selected"].asString());
        if (fire) setOnChanged([this, fire](std::size_t index) {
            if (index < entries_.size()) emit(fire, "Selection Changed", {entries_[index].key, entries_[index].label});
        });
    }

    void replace(NamedItems items) {
        auto previous = selectedKey();
        entries_ = std::move(items);
        setItems(itemLabels(entries_));
        selectKey(previous);
    }
    void selectKey(std::string_view key) {
        if (const auto index = namedIndex(entries_, key)) setCurrent(*index);
    }
    std::string selectedKey() const { return current() < entries_.size() ? entries_[current()].key : std::string{}; }
    std::string selectedText() const { return current() < entries_.size() ? entries_[current()].label : std::string{}; }
    std::int64_t count() const { return static_cast<std::int64_t>(entries_.size()); }
private:
    NamedItems entries_;
};

class FormSpinBox final : public glw::SpinBox {
public:
    FormSpinBox(const FormItem& item, const FormEvent& fire) {
        const ControlSettings settings(item);
        configureField(*this, settings);
        setRange(settings["minimum"].asFloat(), settings["maximum"].asFloat(100));
        setStep(std::clamp(settings["step"].asFloat(1), 0.000001, 1e12));
        setDecimals(static_cast<int>(std::clamp<std::int64_t>(settings["decimals"].asInt(), 0, 6)));
        setValue(settings["value"].asFloat());
        if (fire) setOnChanged([fire](double value) { emit(fire, "Value Changed", {value}); });
    }
};

struct BlockFormat {
    ColorInput foreground, background;
    fg::Font font;
    std::shared_ptr<const std::string> data{};
    bool needsFontLoad() const { return data || !font.file.empty() || font.bold || font.italic; }
};
using FormatInput = std::shared_ptr<const BlockFormat>;

class FormTextEdit final : public glw::TextEdit {
public:
    std::function<void()> saveEdit;
    FormTextEdit(const FormItem& item, const FormEvent& fire) {
        const ControlSettings settings(item);
        configureField(*this, settings);
        setStretch(1);
        setMinimumSize({130, 76});
        setFramed(true);
        setCurrentLineHighlighted(false);
        setLineNumbers(settings["lineNumbers"].asBool());
        setWrap(settings["wrap"].asBool());
        setReadOnly(settings["readOnly"].asBool());
        loadInitialText(*this, *item.control());
        if (fire) setOnChanged([this, fire] {
            if (programmatic_) return;
            if (saveEdit) saveEdit();
            emit(fire, "Text Changed", {text()});
        });
        if (fire) setOnCaretChanged([this, fire](glw::TextPosition caret) {
            if (!programmatic_) emit(fire, "Caret Changed", {static_cast<std::int64_t>(caret.line),
                static_cast<std::int64_t>(fg::utf8::index(line(caret.line), caret.column))});
        });
    }
    glw::TextBlockStyle resolve(const FormatInput& format) const {
        if (!format) return {};
        const auto color = [this](const ColorInput& input) -> std::optional<glw::Color> {
            if (!input) return {};
            if (input->themeIndex) return resolveColor({.themeIndex = input->themeIndex}, context());
            return glw::Color{input->red / 255.f, input->green / 255.f, input->blue / 255.f, input->alpha / 255.f};
        };
        const auto& font = format->font;
        glw::TextBlockStyle style{color(format->foreground), color(format->background), nullptr,
                                  static_cast<float>(font.size), font.underline, font.strikeout};
        if (format->needsFontLoad()) {
            if (!context()) throw fg::ScriptError("A custom font needs a mounted Text Edit.");
            setBlockFont(style, font, format->data);
            try { style.font = &context()->fonts.resolve(*style.face); }
            catch (const std::exception& e) { throw fg::ScriptError("Could not load font " + font.file + ". " + e.what()); }
        }
        return style;
    }
    void appendFormatted(const std::string& text, const FormatInput& format) {
        const ProgrammaticChange change(programmatic_);
        appendBlock(text, resolve(format));
    }
    void appendLine(const std::string& line, glw::LineTone tone = glw::LineTone::Normal) {
        const ProgrammaticChange change(programmatic_);
        append(line, tone);
    }
    void replaceSelection(const std::string& text) {
        const ProgrammaticChange change(programmatic_);
        replace(selection(), text);
    }
    // The graph sees the same code point offsets as Get Text. GLWidgets stores
    // line numbers and UTF-8 byte columns. Avoid joining the document for a query.
    glw::TextPosition advance(glw::TextPosition from, std::uint64_t index) const {
        for (auto i = from.line; i < lineCount(); ++i) {
            const auto column = i == from.line ? from.column : 0;
            const auto rest = std::string_view(line(i)).substr(column);
            const auto count = fg::utf8::length(rest);
            if (index <= count) return {i, column + fg::utf8::offset(rest, static_cast<std::size_t>(index))};
            index -= count + 1;
        }
        return endPosition();
    }
    glw::TextRange range(std::int64_t start, std::int64_t length) const {
        const auto first = advance({}, std::max<std::int64_t>(0, start));
        return {first, length < 0 ? endPosition() : advance(first, static_cast<std::uint64_t>(length))};
    }
    glw::TextPosition endPosition() const { return {lineCount() - 1, line(lineCount() - 1).size()}; }
    std::int64_t indexOf(glw::TextPosition position) const {
        auto index = fg::utf8::index(line(position.line), position.column);
        for (std::size_t i = 0; i < position.line; ++i) index += fg::utf8::length(line(i)) + 1;
        return static_cast<std::int64_t>(index);
    }
private:
    bool programmatic_ = false;
};

using TextTarget = TypedControlReference<FormTextEdit>;

// Keep font errors at the originating node, but let ordinary formatting and
// appends share the same ordered UI queue without waiting for each operation.
template<class Apply>
std::shared_future<void> postTextEdit(TextTarget& target, const FormatInput& style, Apply apply,
                                      std::optional<std::int64_t> batchSize = {}) {
    if (style && style->needsFontLoad())
        return Commands<FormTextEdit>::invokeOnUi<void>(target, std::move(apply)).share();
    if (batchSize) {
        target.requireValid();
        target.dispatch()(TextAppend{*batchSize, [binding = target.binding(), apply = std::move(apply)] {
            if (binding->widget) apply(static_cast<FormTextEdit&>(*binding->widget));
        }});
    } else {
        target.update<FormTextEdit>(std::move(apply));
    }
    static const auto queued = [] {
        std::promise<void> done;
        done.set_value();
        return done.get_future().share();
    }();
    return queued;
}

class FormTableModel final : public glw::TableModel {
public:
    using Rows = std::vector<std::vector<std::string>>;
    FormTableModel(NamedItems columns, bool editable) : columns_(std::move(columns)), editable_(editable) {}
    std::size_t rowCount() const override { return rows_.size(); }
    std::size_t columnCount() const override { return columns_.size(); }
    glw::LocalizedText header(std::size_t col) const override { return glw::LocalizedText(columns_[col].label); }
    Item content(std::size_t row, std::size_t col) const {
        auto it = forms_.find({row, col});
        return it == forms_.end() ? nullptr : it->second;
    }
    glw::ItemFlags flags(std::size_t row, std::size_t col) const override {
        return editable_ && !content(row, col) ? glw::ItemFlags::Editable : glw::ItemFlags::None;
    }
    const std::string& text(std::size_t row, std::size_t col) const {
        static const std::string empty;
        const auto& values = rows_[row];
        return col < values.size() ? values[col] : empty;
    }
    const std::string& columnKey(std::size_t index) const { return columns_[index].key; }
    std::optional<std::size_t> column(std::string_view key) const { return namedIndex(columns_, key); }

    void add(std::vector<std::string> values) {
        if (values.size() > columns_.size()) values.resize(columns_.size());
        const auto index = rows_.size();
        rows_.push_back(std::move(values));
        notifyRowsInserted(index, 1);
    }
    void replace(Rows rows) {
        for (auto& row : rows)
            if (row.size() > columns_.size()) row.resize(columns_.size());
        forms_.clear();
        rows_ = std::move(rows);
        notifyReset();
    }
    bool change(std::size_t row, std::size_t col, std::string text, Item form = {}) {
        if (form) forms_[{row, col}] = std::move(form);
        else if (!forms_.erase({row, col}) && this->text(row, col) == text) return false;
        auto& values = rows_[row];
        if (col >= values.size()) values.resize(col + 1);
        values[col] = std::move(text);
        notifyRowsChanged(row, 1);
        return true;
    }
    void remove(std::size_t row) {
        rows_.erase(rows_.begin() + static_cast<std::ptrdiff_t>(row));
        for (auto it = forms_.lower_bound({row, 0}); it != forms_.end();) {
            auto cell = forms_.extract(it++);
            if (cell.key().first == row) continue;
            cell.mapped()->row = static_cast<std::int64_t>(--cell.key().first);
            forms_.insert(std::move(cell));
        }
        notifyRowsRemoved(row, 1);
    }
private:
    NamedItems columns_;
    Rows rows_;
    std::map<std::pair<std::size_t, std::size_t>, Item> forms_;
    bool editable_;
};

class FormTableView final : public glw::TableView, public ItemHost {
    struct Delegate final : glw::TableTextDelegate {
        FormTableView& view;
        explicit Delegate(FormTableView& table) : TableTextDelegate([data = table.model_](std::size_t row, std::size_t col) {
            return glw::LocalizedText(data->text(row, col));
        }), view(table) {}
        std::unique_ptr<glw::Widget> makeCell(std::size_t) override { return std::make_unique<ItemCell>(view, 12.f); }
        void bindCell(glw::Widget& cell, std::size_t row, std::size_t col) override {
            static_cast<ItemCell&>(cell).bind(view.model_->text(row, col), view.model_->content(row, col));
        }
    };
public:
    FormTableView(const FormItem& item, const FormEvent& fire) {
        const ControlSettings settings(item);
        configureField(*this, settings);
        setStretch(1);
        setMinimumSize({160, 110});
        setHeaderVisible(settings["showHeader"].asBool(true));
        model_ = std::make_shared<FormTableModel>(namedItems(settings["columns"]), settings["editable"].asBool());
        setModel(model_);
        auto delegate = std::make_unique<Delegate>(*this);
        delegate->setOnEdited([data = model_, fire](std::size_t row, std::size_t col, std::string text) {
            if (data->change(row, col, text)) emit(fire, "Cell Edited", {std::int64_t(row), data->columnKey(col), std::move(text)});
        });
        setDelegate(std::move(delegate));
        if (fire) {
            setOnCurrentChanged([this, fire](std::optional<std::size_t>) {
                if (!programmatic_) emit(fire, "Selection Changed", {selectedRow()});
            });
            setOnActivated([fire](std::size_t row) { emit(fire, "Row Activated", {std::int64_t(row)}); });
        }
    }

    std::int64_t selectedRow() const { return current() ? static_cast<std::int64_t>(*current()) : -1; }
    void addRow(std::vector<std::string> values) { model_->add(std::move(values)); }
    void setRows(FormTableModel::Rows rows) {
        const ProgrammaticChange change(programmatic_);
        model_->replace(std::move(rows));
        resetRows(*this);
    }
    std::int64_t rowCount() const { return static_cast<std::int64_t>(model_->rowCount()); }
    void removeRow(std::int64_t row) {
        const ProgrammaticChange change(programmatic_);
        if (row >= 0 && row < rowCount()) model_->remove(static_cast<std::size_t>(row));
    }
    void setCell(std::int64_t row, std::string_view key, std::string text, Item form) {
        if (const auto col = model_->column(key); col && row >= 0 && row < rowCount()) {
            if (form) measureForms(*this);
            model_->change(static_cast<std::size_t>(row), *col, std::move(text), std::move(form));
        }
    }
    std::string cell(std::int64_t row, std::string_view key) const {
        if (const auto col = model_->column(key); col && row >= 0 && row < rowCount())
            return model_->text(static_cast<std::size_t>(row), *col);
        throw fg::ScriptError("Table row or column key was not found.");
    }
private:
    std::shared_ptr<FormTableModel> model_;
    bool programmatic_ = false;
};

struct ListEntry {
    NamedItem item;
    Item content;
};

class FormListView final : public glw::ListView, public ItemHost {
    struct Delegate final : glw::ListDelegate {
        FormListView& view;
        explicit Delegate(FormListView& list) : view(list) {}
        std::unique_ptr<glw::Widget> makeRow() override { return std::make_unique<ItemCell>(view, 12.f); }
        void bindRow(glw::Widget& row, std::size_t index) override {
            const auto& entry = view.entries_[index];
            static_cast<ItemCell&>(row).bind(entry.item.label, entry.content);
        }
    };
public:
    FormListView(const FormItem& item, const FormEvent& fire) {
        const ControlSettings settings(item);
        configureField(*this, settings);
        setStretch(1);
        setMinimumSize({112, 88});
        setEditTriggers(glw::EditTriggers::None);
        setDelegate(std::make_unique<Delegate>(*this));
        setModel(model_);
        replace(namedItems(settings["items"]));
        if (fire) {
            setOnCurrentChanged([this, fire](std::optional<std::size_t> index) {
                if (programmatic_) return;
                if (index) emitItem(fire, "Selection Changed", *index);
                else emit(fire, "Selection Changed", {std::string{}, std::string{}});
            });
            setOnActivated([this, fire](std::size_t index) { emitItem(fire, "Item Activated", index); });
        }
    }

    void replace(NamedItems items) {
        const ProgrammaticChange change(programmatic_);
        auto previous = selectedKey();
        auto labels = itemLabels(items);
        entries_.clear();
        indices_.clear();
        entries_.reserve(items.size());
        for (auto& item : items) {
            indices_.emplace(item.key, entries_.size());
            entries_.push_back({std::move(item), {}});
        }
        model_->setItems(std::move(labels));
        resetRows(*this);
        selectKey(previous);
    }
    void add(ListEntry entry) {
        if (entry.content) measureForms(*this);
        auto [pos, added] = indices_.try_emplace(entry.item.key, entries_.size());
        if (!added) {
            auto& current = entries_[pos->second];
            current = std::move(entry);
            model_->set(pos->second, glw::LocalizedText(current.item.label));
            return;
        }
        entries_.push_back(std::move(entry));
        model_->append(glw::LocalizedText(entries_.back().item.label));
    }
    void remove(std::string_view key) {
        const ProgrammaticChange change(programmatic_);
        if (const auto pos = indices_.find(key); pos != indices_.end()) {
            const auto index = pos->second;
            indices_.erase(pos);
            entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(index));
            for (auto i = index; i < entries_.size(); ++i) indices_.at(entries_[i].item.key) = i;
            model_->remove(index);
        }
    }
    void selectKey(std::string_view key) {
        const ProgrammaticChange change(programmatic_);
        if (const auto pos = indices_.find(key); pos != indices_.end()) setCurrent(pos->second);
        else if (key.empty()) setCurrent(std::nullopt);
    }
    std::string selectedKey() const {
        const auto index = current();
        return index && *index < entries_.size() ? entries_[*index].item.key : std::string{};
    }
    std::string itemText(std::string_view key) const { return entries_[requireIndex(key)].item.label; }
    std::int64_t itemCount() const { return static_cast<std::int64_t>(entries_.size()); }
private:
    void emitItem(const FormEvent& fire, std::string_view event, std::size_t index) const {
        if (index < entries_.size()) emit(fire, event, {entries_[index].item.key, entries_[index].item.label});
    }
    std::size_t requireIndex(std::string_view key) const {
        if (const auto pos = indices_.find(key); pos != indices_.end()) return pos->second;
        throw fg::ScriptError("List item key was not found.");
    }
    std::map<std::string, std::size_t, std::less<>> indices_;
    std::vector<ListEntry> entries_;
    std::shared_ptr<glw::StringListModel> model_ = std::make_shared<glw::StringListModel>();
    bool programmatic_ = false;
};

class FormTreeModel final : public glw::TreeModel {
public:
    explicit FormTreeModel(const fg::Json& rows) {
        std::map<std::string, NamedItems, std::less<>> childrenByParent;
        std::set<std::string> keys;
        for (const auto& row : rows.items()) {
            auto key = row["id"].asString();
            if (key.empty() || !keys.insert(key).second) continue;
            childrenByParent[row["parent"].asString()].push_back({key, row["label"].asString(key)});
        }
        std::vector<glw::TreeNode> pending{glw::TreeNode{0}};
        for (std::size_t i = 0; i < pending.size(); ++i) {
            const auto parent = pending[i];
            const auto group = childrenByParent.find(parent.id ? item(parent).key : std::string{});
            if (group == childrenByParent.end()) continue;
            for (auto& entry : group->second)
                pending.push_back(insert(parent.id ? std::optional{parent} : std::nullopt, std::move(entry)));
        }
    }
    std::size_t childCount(std::optional<glw::TreeNode> parent) const override { return children(parent).size(); }
    glw::TreeNode child(std::optional<glw::TreeNode> parent, std::size_t index) const override { return children(parent)[index]; }
    std::optional<glw::TreeNode> parent(glw::TreeNode node) const override { return entries_.at(node.id).parent; }
    std::optional<glw::TreeNode> find(std::string_view key) const {
        const auto found = keys_.find(key);
        return found == keys_.end() ? std::nullopt : std::optional{found->second};
    }
    const NamedItem& item(glw::TreeNode node) const { return entries_.at(node.id).item; }
    std::int64_t count() const { return static_cast<std::int64_t>(entries_.size()); }

    const Item& content(glw::TreeNode node) const { return entries_.at(node.id).content; }
    void add(std::string_view parentKey, NamedItem item, Item form) {
        const auto parent = find(parentKey);
        if (find(item.key) || (!parentKey.empty() && !parent)) return;
        const auto index = children(parent).size();
        insert(parent, std::move(item), std::move(form));
        notifyInserted(parent, index, 1);
    }
    void remove(std::string_view key) {
        const auto node = find(key);
        if (!node) return;
        const auto owner = parent(*node);
        auto& siblings = children(owner);
        const auto found = std::ranges::find(siblings, *node);
        const auto index = static_cast<std::size_t>(found - siblings.begin());
        siblings.erase(found);
        std::vector<glw::TreeNode> removed{*node};
        for (std::size_t i = 0; i < removed.size(); ++i) {
            const auto entry = entries_.find(removed[i].id);
            removed.insert(removed.end(), entry->second.children.begin(), entry->second.children.end());
            keys_.erase(entry->second.item.key);
            entries_.erase(entry);
        }
        notifyRemoved(owner, index, 1);
    }
    void clear() {
        entries_.clear();
        keys_.clear();
        roots_.clear();
        notifyReset();
    }
private:
    struct Entry { NamedItem item; std::optional<glw::TreeNode> parent; std::vector<glw::TreeNode> children; Item content; };
    const std::vector<glw::TreeNode>& children(std::optional<glw::TreeNode> node) const {
        return node ? entries_.at(node->id).children : roots_;
    }
    std::vector<glw::TreeNode>& children(std::optional<glw::TreeNode> node) {
        return node ? entries_.at(node->id).children : roots_;
    }
    glw::TreeNode insert(std::optional<glw::TreeNode> parent, NamedItem item, Item form = {}) {
        const glw::TreeNode node{next_++};
        keys_.emplace(item.key, node);
        entries_.emplace(node.id, Entry{std::move(item), parent, {}, std::move(form)});
        children(parent).push_back(node);
        return node;
    }
    std::map<std::uint64_t, Entry> entries_;
    std::map<std::string, glw::TreeNode, std::less<>> keys_;
    std::vector<glw::TreeNode> roots_;
    std::uint64_t next_ = 1;
};

class FormTreeView final : public glw::TreeView, public ItemHost {
    struct Delegate final : glw::TreeDelegate {
        FormTreeView& view;
        explicit Delegate(FormTreeView& tree) : view(tree) {}
        std::unique_ptr<glw::Widget> makeCell(std::size_t) override { return std::make_unique<ItemCell>(view); }
        void bindCell(glw::Widget& cell, glw::TreeNode node, std::size_t) override {
            static_cast<ItemCell&>(cell).bind(view.model_->item(node).label, view.model_->content(node));
        }
    };
public:
    FormTreeView(const FormItem& item, const FormEvent& fire) {
        const ControlSettings settings(item);
        configureField(*this, settings);
        setStretch(1);
        setMinimumSize({132, 100});
        setHeaderVisible(false);
        model_ = std::make_shared<FormTreeModel>(settings["nodes"]);
        setModel(model_);
        setDelegate(std::make_unique<Delegate>(*this));
        if (settings["expandAll"].asBool()) expandAll();
        if (fire) {
            setOnCurrentChanged([this, fire](std::optional<glw::TreeNode> node) {
                if (programmatic_) return;
                if (node) emitNode(fire, "Selection Changed", *node);
                else emit(fire, "Selection Changed", {std::string{}, std::string{}});
            });
            setOnActivated([this, fire](glw::TreeNode node) { emitNode(fire, "Node Activated", node); });
        }
    }
    void add(std::string_view parentKey, NamedItem item, Item form) {
        if (form) measureForms(*this);
        model_->add(parentKey, std::move(item), std::move(form));
    }
    void remove(std::string_view key) {
        const ProgrammaticChange change(programmatic_);
        model_->remove(key);
    }
    void clear() {
        const ProgrammaticChange change(programmatic_);
        model_->clear();
        resetRows(*this);
    }
    void selectKey(std::string_view key) {
        const ProgrammaticChange change(programmatic_);
        if (const auto node = model_->find(key)) reveal(*node);
    }
    void setExpandedKey(std::string_view key, bool expanded) {
        const ProgrammaticChange change(programmatic_);
        if (const auto node = model_->find(key)) setExpanded(*node, expanded);
    }
    std::int64_t nodeCount() const { return model_->count(); }
    std::string selectedKey() const {
        const auto node = current();
        return node ? model_->item(*node).key : std::string{};
    }
    std::string nodeText(std::string_view key) const {
        if (const auto node = model_->find(key)) return model_->item(*node).label;
        throw fg::ScriptError("Tree node key was not found.");
    }
private:
    void emitNode(const FormEvent& fire, std::string_view event, glw::TreeNode node) const {
        const auto& item = model_->item(node);
        emit(fire, event, {item.key, item.label});
    }
    std::shared_ptr<FormTreeModel> model_;
    bool programmatic_ = false;
};

template<class T>
std::unique_ptr<T> rangeView(const FormItem& item) {
    const ControlSettings props(item);
    auto view = std::make_unique<T>();
    configureField(*view, props);
    view->setOrientation(props["orientation"].asInt() == 1 ? glw::Orientation::Vertical : glw::Orientation::Horizontal);
    view->setRange(props["minimum"].asFloat(), props["maximum"].asFloat(100));
    view->setValue(props["value"].asFloat());
    return view;
}

template<class T>
void rangeCommands(Commands<T>& commands) {
    commands.add("Set Value", {"Value"}, +[](T& view, double value) { view.setValue(value); });
    commands.add("Set Range", {"Minimum", "Maximum"}, +[](T& view, double low, double high) { view.setRange(low, high); });
    commands.read("Get Value", {}, +[](const T& view) { return view.value(); });
    commands.read("Get Minimum", {}, +[](const T& view) { return view.minimum(); });
    commands.read("Get Maximum", {}, +[](const T& view) { return view.maximum(); });
}

std::vector<ControlType::Property> rangeProperties(bool slider) {
    std::vector<ControlType::Property> fields{
        {"value", "Initial value", slider ? 50.0 : 0.0, {}, -1e12, 1e12, false, -1},
        {"minimum", "Minimum", 0.0, {}, -1e12, 1e12, false, -1},
        {"maximum", "Maximum", 100.0, {}, -1e12, 1e12, false, -1}
    };
    if (slider) {
        fields.push_back({"step", "Step", 1.0, {}, 0, 1e12, false, -1});
        fields.push_back({"enabled", "Enabled", true});
    } else fields.push_back({"percentage", "Show percentage", true});
    fields.push_back({"orientation", "Orientation", 0, {"Horizontal", "Vertical"}});
    fields.push_back({"tooltip", "Tooltip", ""});
    return fields;
}

template<class View>
void addFieldCommands(Commands<View>& commands) {
    commands.add("Set Enabled", {"Enabled"}, +[](View& view, bool value) { view.setEnabled(value); });
}

}

void ItemContext::trackEditor(glw::Widget& widget, std::weak_ptr<ItemContext> item, std::string id) {
    auto& editor = static_cast<FormTextEdit&>(widget);
    editor.saveEdit = [item, id = std::move(id), &editor] {
        if (auto row = item.lock()) storeInitialText(row->edits[id], editor);
    };
}

ControlType comboBoxType() {
    return {.type = "ComboBox", .events = {{"Selection Changed", {{"Key", "string"}, {"Text", "string"}}}},
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<FormComboBox>(item, fire); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormComboBox> commands{reg, id, widget, dispatch, "FormComboBox"};
            commands.validated("Set Items", {"Labels", "Keys"}, +makeNamedItems,
                +[](FormComboBox& view, NamedItems items) { view.replace(std::move(items)); });
            commands.add("Set Selected Key", {"Key"}, +[](FormComboBox& view, std::string key) { view.selectKey(key); });
            commands.read("Get Selected Key", {}, +[](const FormComboBox& view) { return view.selectedKey(); });
            commands.read("Get Selected Text", {}, +[](const FormComboBox& view) { return view.selectedText(); });
            commands.read("Get Item Count", {}, +[](const FormComboBox& view) { return view.count(); });
            addFieldCommands(commands);
        },
        .properties = {{"searchable", "Searchable", false}, {"enabled", "Enabled", true}, {"tooltip", "Tooltip", ""}},
        .targetType = "FormComboBox", .targetLabel = "Combo Box", .target = makeTarget<TypedControlReference<FormComboBox>>};
}

ControlType spinBoxType() {
    return {.type = "SpinBox", .events = {{"Value Changed", {{"Value", "float"}}}},
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<FormSpinBox>(item, fire); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormSpinBox> commands{reg, id, widget, dispatch, "FormSpinBox"};
            commands.add("Set Value", {"Value"}, +[](FormSpinBox& view, double value) { view.setValue(value); });
            commands.read("Get Value", {}, +[](const FormSpinBox& view) { return view.value(); });
            addFieldCommands(commands);
        },
        .properties = {{"value", "Initial value", 0.0, {}, -1e12, 1e12, false, -1},
            {"minimum", "Minimum", 0.0, {}, -1e12, 1e12, false, -1}, {"maximum", "Maximum", 100.0, {}, -1e12, 1e12, false, -1},
            {"step", "Step", 1.0, {}, 0.000001, 1e12, false, -1}, {"decimals", "Decimals", 0, {}, 0, 6},
            {"enabled", "Enabled", true}, {"tooltip", "Tooltip", ""}},
        .targetType = "FormSpinBox", .targetLabel = "Spin Box", .target = makeTarget<TypedControlReference<FormSpinBox>>};
}

ControlType radioButtonType() {
    using Radio = glw::RadioButton;
    return {.type = "RadioButton", .events = {{"Selected"}},
        .create = [](const FormItem& item, FormEvent fire) {
            const ControlSettings settings(item);
            auto view = std::make_unique<Radio>(Radio::Props{.text = glw::LocalizedText(item.title),
                .checked = settings["checked"].asBool(), .onSelected = [fire] { emit(fire, "Selected"); }});
            configureField(*view, settings);
            return view;
        },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<Radio> commands{reg, id, widget, dispatch, "FormRadioButton"};
            commands.add("Set Checked", {"Checked"}, +[](Radio& view, bool checked) { view.setChecked(checked); });
            commands.read("Is Checked", {}, +[](const Radio& view) { return view.checked(); });
            commands.add("Set Text", {"Text"}, +[](Radio& view, std::string text) { view.setText(glw::LocalizedText(std::move(text))); });
            addFieldCommands(commands);
        },
        .properties = {{"checked", "Initially checked", false}, {"group", "Group name", ""},
                       {"enabled", "Enabled", true}, {"tooltip", "Tooltip", ""}},
        .setTitle = [](glw::Widget& widget, const std::string& text) { static_cast<Radio&>(widget).setText(glw::LocalizedText(text)); },
        .targetType = "FormRadioButton", .targetLabel = "Radio Button", .target = makeTarget<TypedControlReference<Radio>>};
}

ControlType progressBarType() {
    using Bar = glw::ProgressBar;
    return {.type = "ProgressBar",
        .create = [](const FormItem& item, FormEvent) {
            auto view = rangeView<Bar>(item);
            view->setShowPercentage(ControlSettings(item)["percentage"].asBool(true));
            return view;
        },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<Bar> commands{reg, id, widget, dispatch, "FormProgressBar"};
            rangeCommands(commands);
            commands.add("Set Show Percentage", {"Show"}, +[](Bar& view, bool show) { view.setShowPercentage(show); });
            commands.read("Get Percentage", {}, +[](const Bar& view) { return view.fraction() * 100; });
        },
        .properties = rangeProperties(false),
        .targetType = "FormProgressBar", .targetLabel = "Progress Bar", .target = makeTarget<TypedControlReference<Bar>>};
}

ControlType sliderType() {
    using Slider = glw::Slider;
    return {.type = "Slider", .events = {{"Value Changed", {{"Value", "float"}}}},
        .create = [](const FormItem& item, FormEvent fire) {
            auto view = rangeView<Slider>(item);
            view->setStep(ControlSettings(item)["step"].asFloat(1));
            if (fire) view->setOnChanged([fire](double value) { emit(fire, "Value Changed", {value}); });
            return view;
        },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<Slider> commands{reg, id, widget, dispatch, "FormSlider"};
            rangeCommands(commands);
            commands.add("Set Step", {"Step"}, +[](Slider& view, double step) { view.setStep(step); });
            addFieldCommands(commands);
        },
        .properties = rangeProperties(true),
        .targetType = "FormSlider", .targetLabel = "Slider", .target = makeTarget<TypedControlReference<Slider>>};
}

ControlType tableViewType() {
    return {.type = "TableView", .events = {{"Selection Changed", {{"Row", "int"}}}, {"Row Activated", {{"Row", "int"}}},
                                            {"Cell Message", {{"Row", "int"}, {"Column", "string"}, {"Message", "string"}}},
                                            {"Cell Edited", {{"Row", "int"}, {"Column", "string"}, {"Text", "string"}}}},
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<FormTableView>(item, fire); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormTableView> commands{reg, id, widget, dispatch, "FormTableView"};
            commands.add("Add Row", {"Values"}, +[](FormTableView& view, std::vector<std::string> values) {
                view.addRow(std::move(values));
            });
            commands.add("Set Rows", {"Rows"}, +[](FormTableView& view, FormTableModel::Rows rows) { view.setRows(std::move(rows)); });
            commands.add("Remove Row", {"Row"}, +[](FormTableView& view, std::int64_t row) { view.removeRow(row); });
            commands.add("Clear", {}, +[](FormTableView& view) { view.setRows({}); });
            struct CellValue { std::int64_t row; std::string column, text; Item form; };
            commands.validated("Set Cell", {"Row", "Column", "Text", "Form"},
                +[](std::int64_t row, std::string column, std::string text, std::string source) {
                    auto form = itemForm(std::move(source), text, {}, row, column);
                    return CellValue{row, std::move(column), std::move(text), std::move(form)};
                }, +[](FormTableView& view, CellValue cell) {
                    view.setCell(cell.row, cell.column, std::move(cell.text), std::move(cell.form));
                });
            commands.read("Get Cell", {"Row", "Column"}, +[](const FormTableView& view, std::int64_t row, std::string col) {
                return view.cell(row, col);
            });
            commands.read("Get Row Count", {}, +[](const FormTableView& view) { return view.rowCount(); });
            commands.read("Get Selected Row", {}, +[](const FormTableView& view) { return view.selectedRow(); },
                "Returns a zero-based row, or -1 when there is no selection.");
            addFieldCommands(commands);
        },
        .properties = {{"showHeader", "Show header", true}, {"editable", "Editable cells", false},
                       {"enabled", "Enabled", true}, {"tooltip", "Tooltip", ""}},
        .targetType = "FormTableView", .targetLabel = "Table View", .target = makeTarget<TypedControlReference<FormTableView>>};
}

ControlType textEditType() {
    return {.type = "TextEdit", .events = {{"Text Changed", {{"Text", "string"}}},
        {"Caret Changed", {{"Line", "int"}, {"Column", "int"}}}},
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<FormTextEdit>(item, fire); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormTextEdit> commands{reg, id, widget, dispatch, "FormTextEdit"};
            addTextPlacement(commands);
            addLineSpacing(commands);
            reg.registerClass<BlockFormat>("TextBlockStyle", "UI|Text");
            reg.addFunction("UI.Make Text Style", [](ColorInput foreground, ColorInput background, double size,
                                                       std::string file, std::int64_t face, bool underline, bool strikeout) {
                if (!std::isfinite(size) || size < 0 || size > 512) throw fg::ScriptError("Font size must be between 0 and 512.");
                if (face < 0 || face > 65535) throw fg::ScriptError("Invalid font face index.");
                return std::make_shared<BlockFormat>(BlockFormat{std::move(foreground), std::move(background),
                    {size, false, false, underline, strikeout, std::move(file), face}});
            }, {"Foreground", "Background", "Size", "Font File", "Face", "Underline", "Strikeout"})
                .makePure().withCategory("UI|Text").withResultName("Style").withKeywords("font highlight color format rich text")
                .withDoc("Leave colors and Font File unset and Size at zero to inherit. Use a TTF or OTF file for a specific face, including bold or italic. Face is the zero-based index in a font collection.");
            reg.mutableFunction("UI.Make Text Style")->userCreatable = false;
            reg.addFunction("UI.Get Text Style", [](std::string name) {
                const auto& style = projectTextStyle(name);
                auto result = std::make_shared<BlockFormat>();
                result->font = controlFont(style.properties);
                result->data = style.fontData;
                const auto& ink = style.properties["textColor"].asString();
                if (!ink.empty()) result->foreground = std::make_shared<fg::Color>(fg::Color::parse(ink));
                return result;
            }, {"Name"}).makePure().withCategory("UI|Text").withResultName("Style")
                .withDoc("Use a named project style, including its embedded font, in a text block or selection.");
            reg.addFunction("UI.Text Style", [](ColorInput foreground, ColorInput background, fg::Font font) {
                font.validate();
                return std::make_shared<BlockFormat>(BlockFormat{std::move(foreground), std::move(background), std::move(font)});
            }, {"Foreground", "Background", "Font"}).makePure().withCategory("UI|Text").withResultName("Style")
                .withTitle("Make Text Style").withKeywords("font highlight color format rich text")
                .withDoc("Combine text and background colors with a Font. Unset colors and size zero inherit from Text Edit.");
            commands.methods->method("Append Text Block", [](TextTarget& target,
                    std::string text, FormatInput style, std::int64_t batchSize) -> std::shared_future<void> {
                if (batchSize < 0) throw fg::ScriptError("Batch Size cannot be negative.");
                return postTextEdit(target, style, [text = std::move(text), style](FormTextEdit& view) {
                    view.appendFormatted(text, style);
                }, batchSize);
            }, {"Text", "Style", "Batch Size"}).describe(
                "Append styled text. Only explicit newlines start a new line. Batch Size counts consecutive blocks across editors in this form. "
                "1 posts immediately, 0 groups until the event ends. Other UI commands and custom font loads flush pending blocks.");
            reg.mutableFunction("FormTextEdit.Append Text Block")->withDefault(2, fg::Value(1));
            commands.methods->method("Set Selection Style", [](TextTarget& target, FormatInput style,
                                                               std::int64_t start, std::int64_t length) {
                return postTextEdit(target, style, [style, start, length](FormTextEdit& view) {
                    const auto range = start < 0 ? view.selection() : view.range(start, length);
                    if (range.from != range.to) view.setBlockStyle(range, view.resolve(style));
                });
            }, {"Style", "Start", "Length"}).describe(
                "Style the current selection (Start = -1) or a zero-based character range without moving the caret. "
                "A negative Length extends to the end. Leave Style disconnected to clear formatting.");
            reg.mutableFunction("FormTextEdit.Set Selection Style")->withDefault(1, -1).withDefault(2, -1)
                .withKeywords("set text style range highlight format");
            commands.add("Set Wrap Text", {"Wrap"}, +[](FormTextEdit& view, bool value) { view.setWrap(value); });
            using Tone = glw::LineTone;
            reg.registerEnum<Tone>("LineTone", "UI").value("Normal", Tone::Normal).value("Muted", Tone::Muted)
                .value("Success", Tone::Success).value("Warning", Tone::Warning).value("Error", Tone::Error);
            commands.add("Set Text", {"Text"}, +[](FormTextEdit& view, std::string text) { view.setText(text); });
            const auto appendLine = +[](FormTextEdit& view, std::string text, Tone tone) {
                view.appendLine(text, tone);
            };
            commands.add("Append Line", {"Text", "Tone"}, appendLine);
            reg.mutableFunction("FormTextEdit.Append Line")->withKeywords("append styled line tone");
            // Graphs saved with the separate operation still resolve it.
            commands.add("Append Styled Line", {"Text", "Tone"}, appendLine);
            reg.mutableFunction("FormTextEdit.Append Styled Line")->userCreatable = false;
            commands.add("Scroll To End", {}, +[](FormTextEdit& view) { view.scrollTo(view.endPosition()); });
            commands.add("Select All", {}, +[](FormTextEdit& view) { view.selectAll(); });
            commands.add("Set Selection", {"Start", "Length"}, +[](FormTextEdit& view, std::int64_t start, std::int64_t length) {
                const auto range = view.range(start, length);
                view.select(range.from, range.to);
            });
            commands.methods->describe("Start is a zero-based character index. A negative Length selects to the end.");
            commands.read("Get Selected Text", {}, +[](const FormTextEdit& view) { return view.text(view.selection()); });
            commands.read("Get Selection Start", {}, +[](const FormTextEdit& view) { return view.indexOf(view.selection().from); });
            commands.read("Get Selection Length", {}, +[](const FormTextEdit& view) {
                const auto range = view.selection();
                return view.indexOf(range.to) - view.indexOf(range.from);
            });
            commands.add("Replace Selection", {"Text"}, +[](FormTextEdit& view, std::string text) { view.replaceSelection(text); });
            commands.add("Set Line Numbers", {"Visible"}, +[](FormTextEdit& view, bool visible) { view.setLineNumbers(visible); });
            commands.add("Clear", {}, +[](FormTextEdit& view) { view.setText({}); });
            commands.add("Set Read Only", {"Read Only"}, +[](FormTextEdit& view, bool value) { view.setReadOnly(value); });
            commands.read("Get Text", {}, +[](const FormTextEdit& view) { return view.text(); });
            addFieldCommands(commands);
        },
        .properties = {{"text", "Initial text", ""}, {"readOnly", "Read only", false}, {"lineNumbers", "Line numbers", false},
                       {"wrap", "Wrap text", false}, {"scrollGroup", "Vertical scroll group", ""},
                       {"enabled", "Enabled", true}, {"tooltip", "Tooltip", ""}},
        .targetType = "FormTextEdit", .targetLabel = "Text Edit", .target = makeTarget<TypedControlReference<FormTextEdit>>};
}

const ControlType& tabViewType() {
    static const ControlType type{.type = "TabView", .events = {{"Active Tab Changed", {{"Key", "string"}}}},
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormTabView> commands{reg, id, widget, dispatch, "FormTabView"};
            commands.add("Set Active Tab", {"Key"}, +[](FormTabView& view, std::string key) { view.selectKey(key); });
            commands.read("Get Active Tab", {}, +[](const FormTabView& view) { return view.activeKey(); });
            commands.read("Get Tab Count", {}, +[](const FormTabView& view) { return static_cast<std::int64_t>(view.count()); });
        },
        .targetType = "FormTabView", .targetLabel = "Tab View", .target = makeTarget<TypedControlReference<FormTabView>>};
    return type;
}

ControlType listViewType() {
    return {.type = "ListView", .events = {{"Selection Changed", {{"Key", "string"}, {"Text", "string"}}},
                                           {"Item Message", {{"Key", "string"}, {"Message", "string"}}},
                                           {"Item Activated", {{"Key", "string"}, {"Text", "string"}}}},
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<FormListView>(item, fire); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormListView> commands{reg, id, widget, dispatch, "FormListView"};
            commands.validated("Set Items", {"Labels", "Keys"}, +makeNamedItems,
                +[](FormListView& view, NamedItems items) { view.replace(std::move(items)); });
            commands.validated("Add Item", {"Key", "Text", "Form"},
                +[](std::string key, std::string text, std::string source) {
                    if (key.empty()) throw fg::ScriptError("An item needs a key.");
                    auto form = itemForm(std::move(source), text, key);
                    return ListEntry{{std::move(key), std::move(text)}, std::move(form)};
                }, +[](FormListView& view, ListEntry item) { view.add(std::move(item)); });
            commands.add("Remove Item", {"Key"}, +[](FormListView& view, std::string key) { view.remove(key); });
            commands.add("Clear", {}, +[](FormListView& view) { view.replace({}); });
            commands.add("Set Selected Key", {"Key"}, +[](FormListView& view, std::string key) { view.selectKey(key); });
            commands.read("Get Selected Key", {}, +[](const FormListView& view) { return view.selectedKey(); });
            commands.read("Get Item Text", {"Key"}, +[](const FormListView& view, std::string key) { return view.itemText(key); });
            commands.read("Get Item Count", {}, +[](const FormListView& view) { return view.itemCount(); });
            addFieldCommands(commands);
        },
        .properties = {{"enabled", "Enabled", true}, {"tooltip", "Tooltip", ""}},
        .targetType = "FormListView", .targetLabel = "List View", .target = makeTarget<TypedControlReference<FormListView>>};
}

ControlType treeViewType() {
    struct Node { std::string parent; NamedItem item; Item form; };
    return {.type = "TreeView", .events = {{"Selection Changed", {{"Key", "string"}, {"Text", "string"}}},
                                           {"Item Message", {{"Key", "string"}, {"Message", "string"}}},
                                           {"Node Activated", {{"Key", "string"}, {"Text", "string"}}}},
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<FormTreeView>(item, fire); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormTreeView> commands{reg, id, widget, dispatch, "FormTreeView"};
            commands.validated("Add Node", {"Key", "Text", "Parent", "Form"},
                +[](std::string key, std::string text, std::string parent, std::string source) {
                    if (key.empty()) throw fg::ScriptError("A tree node needs a key.");
                    auto form = itemForm(std::move(source), text, key);
                    return Node{std::move(parent), {std::move(key), std::move(text)}, std::move(form)};
                }, +[](FormTreeView& view, Node node) { view.add(node.parent, std::move(node.item), std::move(node.form)); });
            commands.add("Remove Node", {"Key"}, +[](FormTreeView& view, std::string key) { view.remove(key); });
            commands.add("Clear", {}, +[](FormTreeView& view) { view.clear(); });
            commands.add("Set Expanded", {"Key", "Expanded"}, +[](FormTreeView& view, std::string key, bool value) {
                view.setExpandedKey(key, value);
            });
            commands.add("Set Selected Key", {"Key"}, +[](FormTreeView& view, std::string key) { view.selectKey(key); });
            commands.read("Get Selected Key", {}, +[](const FormTreeView& view) { return view.selectedKey(); });
            commands.read("Get Node Text", {"Key"}, +[](const FormTreeView& view, std::string key) { return view.nodeText(key); });
            commands.read("Get Node Count", {}, +[](const FormTreeView& view) { return view.nodeCount(); });
            addFieldCommands(commands);
        },
        .properties = {{"expandAll", "Initially expanded", false}, {"enabled", "Enabled", true}, {"tooltip", "Tooltip", ""}},
        .targetType = "FormTreeView", .targetLabel = "Tree View", .target = makeTarget<TypedControlReference<FormTreeView>>};
}
}
