// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Form.hpp"
#include <GLWidgets/Widgets/Label.hpp>
#include <utility>

namespace flowgui::controls {

// The model owns this record. A recycled cell and any outstanding callbacks
// have only weak references, so even reusing the same key starts a new lifetime.
struct ItemContext {
    std::string source, key, text, column;
    std::atomic<std::int64_t> row{-1}; // rows above this cell may be removed
    std::string state;                 // accessed only by the shared script executor
    std::map<std::string, fg::Value> fields; // typed Logic values, also executor-only

    // Only the UI thread reads or writes these. Store user edits, never a widget
    // or a callback. Pristine rows and password fields keep no additional data.
    std::map<std::string, Control> edits;
    void remember(const std::string& id, const std::string& type, std::string_view event, const fg::Value& value);
    void restore(FormItem& target) const;
    static void trackEditor(glw::Widget& widget, std::weak_ptr<ItemContext> item, std::string id);
};
using Item = std::shared_ptr<ItemContext>;

inline Item itemForm(std::string source, const std::string& text, std::string key = {},
                     std::int64_t row = -1, std::string column = {}) {
    if (source.empty()) return {};
    auto* vm = fg::currentInstance();
    auto* owner = vm ? static_cast<const FormBindings*>(vm->userData()) : nullptr;
    if (!owner || !owner->project || !source.starts_with("form:") || !owner->project->forms.contains(source.substr(5)))
        throw fg::ScriptError("Choose an item form in this project.");
    auto item = std::make_shared<ItemContext>();
    item->source = std::move(source);
    item->text = text;
    item->key = std::move(key);
    item->row = row;
    item->column = std::move(column);
    return item;
}

struct ItemHost {
    using Factory = std::function<std::unique_ptr<glw::Widget>(const Item&, bool measureOnly)>;
    Factory createItemForm;
    bool measured = false;
    template<class View> void measureForms(View& view) {
        if (!measured) view.setRowHeight(0.f);
        measured = true;
    }
    template<class View> void resetRows(View& view) {
        if (measured) view.setRowHeight(std::nullopt);
        measured = false;
    }
};

// List, tree and table delegates share the same recycled host. Only a
// mounted child owns controls, timers and an event context.
class ItemCell final : public glw::Widget {
public:
    explicit ItemCell(const ItemHost& host, float inset = 6) : host_(host), inset_(inset) {
        setClipsChildren(true);
    }
    void bind(const std::string& text, const Item& item) {
        if (item && item == item_.lock() && child_) return;
        detach();
        item_ = item;
        if (item) {
            setPadding({});
            mount(item);
        } else {
            setPadding({inset_, 0, inset_, 0});
            if (!label_) {
                label_ = &add(std::make_unique<glw::Label>(glw::Label::Props{.elide = true}));
                label_->setAlignment(glw::Alignment::Stretch, glw::Alignment::Center);
            }
            label_->setText(glw::LocalizedText(text));
            label_->setVisible(true);
        }
    }
private:
    void detach() {
        if (child_) removeChild(*std::exchange(child_, nullptr));
    }
    void mount(const Item& item) {
        if (label_) label_->setVisible(false);
        // TableView disables hit testing on its width probe. TreeView wraps
        // that probe around the first column to include the disclosure arrow.
        const bool measureOnly = !hitTestVisible() || (parent() && !parent()->hitTestVisible());
        if (host_.createItemForm) child_ = &addChild(host_.createItemForm(item, measureOnly));
    }
    void arrangeContent(const glw::Rect& rect) override {
        // GLWidgets parks spare rows and cells at zero height or width.
        if (size().height <= 0 || size().width <= 0) {
            detach();
            return;
        }
        if (!child_) {
            if (auto item = item_.lock()) mount(item);
        }
        Widget::arrangeContent(rect);
    }
    const ItemHost& host_;
    float inset_;
    std::weak_ptr<ItemContext> item_;
    glw::Label* label_ = nullptr;
    glw::Widget* child_ = nullptr;
};
} // namespace flowgui::controls
