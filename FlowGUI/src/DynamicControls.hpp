// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ControlSupport.hpp"
#include "FormLayoutView.hpp"

namespace flowgui::controls {

// The Designer supplies a named horizontal or vertical host. Nested runtime
// layouts forward button clicks to the same host, identified by a script key.
struct StackReference final : ControlReference {
    using ControlReference::ControlReference;
    using Ui = Commands<glw::Widget, ControlReference>;
    FormEvent fire;
    glw::Widget* content = nullptr; // inner stack when wrapped by a scroll area
    int depth = 0;

    template<class Target>
    auto append(const char* type, std::string text = {}, std::string key = {}, bool checked = false) const {
        return Ui::invokeOnUi<std::shared_ptr<Target>>(*this,
            [parent = binding(), send = fire, post = dispatch(), content = content, depth = depth,
             type, checked, text = std::move(text), key = std::move(key)](glw::Widget& host) mutable {
                if (depth >= Form::maxDepth) throw fg::ScriptError("Layouts are nested too deeply.");
                std::unique_ptr<glw::Widget> view;
                if constexpr (std::is_same_v<Target, StackReference>) {
                    FormLayout layout;
                    layout.kind = std::string_view(type) == "Horizontal" ? LayoutKind::Horizontal : LayoutKind::Vertical;
                    layout.margins = {};
                    view = std::make_unique<glw::Widget>();
                    buildLayout(*view, layout, {});
                } else {
                    FormItem item{.title = std::move(text), .content = Control{type}};
                    FormEvent callback;
                    if (std::string_view(type) == "LineEdit") item.control()->properties.set("text", std::move(item.title));
                    if (std::string_view(type) == "CheckBox") item.control()->properties.set("checked", checked);
                    if (send) {
                        callback = [send, key](std::string_view event, std::vector<fg::Value> args) {
                            if (event == "Clicked") send("Button Clicked", {key});
                            else if (event == "Text Changed" || event == "Submitted" || event == "Toggled") {
                                args.insert(args.begin(), fg::Value(key));
                                send(event, std::move(args));
                            }
                        };
                    }
                    view = findControl(standardControls(), type).create(item, std::move(callback));
                }
                auto target = std::make_shared<Target>(*view, post, key.empty() ? type : key);
                if constexpr (std::is_same_v<Target, StackReference>) {
                    target->fire = send;
                    target->depth = depth + 1;
                }
                target->binding()->parent = parent;
                parent->children.push_back(target->binding());
                try {
                    (content ? *content : host).addChild(std::move(view));
                } catch (...) {
                    parent->children.pop_back();
                    throw;
                }
                return target;
            });
    }

    static void detach(const Binding& child) {
        auto& widget = *child->widget;
        child->invalidate();
        widget.parent()->removeChild(widget);
    }

    auto clear() {
        return Ui::invokeOnUi<void>(*this, [parent = binding()](glw::Widget&) {
            for (auto& child : parent->children) detach(child);
            parent->children.clear();
        });
    }

    static auto remove(ControlReference& target) {
        return Ui::invokeOnUi<void>(target, [child = target.binding()](glw::Widget&) {
            auto parent = child->parent.lock();
            if (!parent) throw fg::ScriptError("Remove Control requires a control added by Logic.");
            detach(child);
            std::erase(parent->children, child);
        });
    }
};

inline const ControlType& stackType() {
    static const ControlType type{.type = "StackLayout", .events = {
            {"Button Clicked", {{"Key", "string"}}},
            {"Text Changed", {{"Key", "string"}, {"Text", "string"}}},
            {"Submitted", {{"Key", "string"}, {"Text", "string"}}},
            {"Toggled", {{"Key", "string"}, {"Checked", "bool"}}}},
        .targetType = "FormStackLayout", .targetLabel = "Layout", .target = makeTarget<StackReference>};
    return type;
}

} // namespace flowgui::controls
