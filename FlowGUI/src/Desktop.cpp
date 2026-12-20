// SPDX-License-Identifier: GPL-3.0-only
#include "ControlSupport.hpp"
#include <GLWidgets/Widgets/MenuBar.hpp>
#include <GLWidgets/Widgets/ToolBar.hpp>

namespace flowgui {
namespace {
std::shared_ptr<glw::Action> makeAction(const fg::Json& settings, std::function<void(bool)> trigger) {
    auto action = std::make_shared<glw::Action>(glw::LocalizedText(settings["text"].asString()));
    action->setEnabled(settings["enabled"].asBool(true));
    action->setVisible(settings["visible"].asBool(true));
    action->setToolTip(glw::LocalizedText(settings["tooltip"].asString()));
    if (const auto shortcut = glw::Shortcut::parse(settings["shortcut"].asString())) action->setShortcut(*shortcut);
    action->setIcon(resourceIcon(settings["icon"]));
    action->setCheckable(settings["checkable"].asBool());
    action->setChecked(action->checkable() && settings["checked"].asBool());
    action->setOnTriggered([trigger = std::move(trigger), weak = std::weak_ptr(action)] {
        if (const auto current = weak.lock()) trigger(current->checked());
    });
    return action;
}

struct ActionReference {
    std::shared_ptr<glw::Action> action;
    UiDispatch dispatch;
    template<class F> void apply(F fn) const {
        dispatch([action = action, fn = std::move(fn)] { fn(*action); });
    }
};
}

FormActions makeActions(const std::vector<FormAction>& definitions, FormEvent fire) {
    FormActions result;
    for (const auto& def : definitions)
        result.emplace(def.id, makeAction(def.settings, [fire, event = def.event()](bool checked) {
            controls::emit(fire, event, {checked});
        }));
    return result;
}

void bindAction(fg::Registry& reg, const FormAction& def) {
    reg.addTransientEvent(def.event(), {{"Checked", "bool"}});
    reg.addHostVariable(def.key(), def.displayName(), "FormAction", [key = def.key()](fg::Instance& instance) {
        if (const auto* state = static_cast<const FormBindings*>(instance.userData()))
            return state->target(key);
        throw fg::ScriptError("Form action is unavailable: " + key);
    }, "Action");
}

void attachAction(fg::Registry& reg, const std::string& key, std::shared_ptr<glw::Action> action, const UiDispatch& dispatch, FormBindings& bindings) {
    bindings.controls.emplace(key, reg.wrap(std::make_shared<ActionReference>(ActionReference{std::move(action), dispatch})));
}

namespace controls {
void registerActions(fg::Registry& reg) {
    auto methods = reg.registerClass<ActionReference>("FormAction", "UI");
    methods.method("Set Enabled", [](ActionReference& ref, bool enabled) {
        ref.apply([enabled](auto& action) { action.setEnabled(enabled); });
    }, {"Enabled"});
    methods.method("Set Visible", [](ActionReference& ref, bool visible) {
        ref.apply([visible](auto& action) { action.setVisible(visible); });
    }, {"Visible"});
    methods.method("Set Tooltip", [](ActionReference& ref, std::string text) {
        ref.apply([text = std::move(text)](auto& action) { action.setToolTip(glw::LocalizedText(text)); });
    }, {"Text"});
    methods.method("Set Checked", [](ActionReference& ref, bool checked) {
        ref.apply([checked](auto& action) { if (action.checkable()) action.setChecked(checked); });
    }, {"Checked"});
    methods.method("Set Text", [](ActionReference& ref, std::string text) {
        ref.apply([text = std::move(text)](auto& action) { action.setText(glw::LocalizedText(text)); });
    }, {"Text"});
    methods.method("Trigger", [](ActionReference& ref) { ref.apply([](auto& action) { action.trigger(); }); });
    const auto read = [](const ActionReference& ref, auto get) {
        auto result = std::make_shared<std::promise<decltype(get(*ref.action))>>();
        auto future = result->get_future();
        ref.apply([result, get](auto& action) { result->set_value(get(action)); });
        return future;
    };
    methods.method("Is Checked", [read](const ActionReference& ref) { return read(ref, [](auto& a) { return a.checked(); }); });
    methods.method("Is Enabled", [read](const ActionReference& ref) { return read(ref, [](auto& a) { return a.enabled(); }); });
    methods.method("Is Visible", [read](const ActionReference& ref) { return read(ref, [](auto& a) { return a.visible(); }); });
    methods.method("Get Text", [read](const ActionReference& ref) { return read(ref, [](auto& a) { return a.text().source; }); });
}

namespace {
template<class Base>
class ActionBar final : public Base {
public:
    ActionBar(const FormItem& item, const FormEvent& fire, const FormActions& shared) {
        const ControlSettings settings(item);
        if constexpr (std::is_same_v<Base, glw::MenuBar>) {
            this->setAlignment(glw::Alignment::Stretch, glw::Alignment::Start);
            std::vector<glw::MenuItem> menus;
            for (const auto& menu : settings["menus"].items())
                menus.push_back({.text = glw::LocalizedText(menu["text"].asString()), .items = readItems(menu["items"], fire, shared, 1)});
            this->setMenus(std::move(menus));
        } else {
            this->setOrientation(settings["vertical"].asBool() ? glw::Orientation::Vertical : glw::Orientation::Horizontal);
            for (auto& entry : readItems(settings["menus"], fire, shared, 1)) {
                if (entry.action) this->addAction(std::move(entry.action), settings["showText"].asBool());
                else this->addSeparator();
            }
        }
    }

    void setActionEnabled(const std::string& key, bool enabled) {
        if (const auto it = actions_.find(key); it != actions_.end()) it->second->setEnabled(enabled);
    }
    void setActionChecked(const std::string& key, bool checked) {
        if (const auto it = actions_.find(key); it != actions_.end() && it->second->checkable()) it->second->setChecked(checked);
    }

private:
    std::vector<glw::MenuItem> readItems(const fg::Json& entries, const FormEvent& fire, const FormActions& shared, int depth) {
        if (depth > Form::maxDepth) throw fg::ScriptError("Menu nesting is too deep.");
        std::vector<glw::MenuItem> items;
        for (const auto& item : entries.items()) {
            const auto kind = item["kind"].asString("action");
            const glw::LocalizedText text(item["text"].asString());
            if (kind == "separator") {
                items.push_back(glw::MenuItem::separatorItem());
            } else if (kind == "submenu") {
                items.push_back({.text = text, .enabled = item["enabled"].asBool(true),
                                 .items = readItems(item["items"], fire, shared, depth + 1), .icon = resourceIcon(item["icon"])});
            } else {
                const auto key = item["id"].asString();
                const auto reference = item["action"].asString();
                std::shared_ptr<glw::Action> action;
                if (reference.empty()) {
                    action = makeAction(item, [fire, key](bool checked) { emit(fire, "Action Triggered", {key, checked}); });
                } else {
                    const auto found = shared.find(reference);
                    if (found == shared.end()) {
                        if (!fire) continue;
                        throw fg::ScriptError("Missing shared action: " + reference);
                    }
                    action = found->second;
                }
                if (key.empty() || !actions_.emplace(key, action).second)
                    throw fg::ScriptError("Each menu action needs a unique, nonempty key.");
                items.push_back({.action = std::move(action)});
            }
        }
        return items;
    }
    FormActions actions_;
};

template<class Base>
ControlType barType(const char* type, const char* target, const char* label, fg::Json rows) {
    using Bar = ActionBar<Base>;
    return {.type = type, .events = {{"Action Triggered", {{"Key", "string"}, {"Checked", "bool"}}}},
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<Bar>(item, fire, FormActions{}); },
        .operations = [target](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<Bar> commands{reg, id, widget, dispatch, target};
            commands.add("Set Action Enabled", {"Key", "Enabled"}, +[](Bar& bar, std::string key, bool enabled) {
                bar.setActionEnabled(key, enabled);
            });
            commands.add("Set Action Checked", {"Key", "Checked"}, +[](Bar& bar, std::string key, bool checked) {
                bar.setActionChecked(key, checked);
            });
        },
        .properties = {{"menus", "Menus", std::move(rows)}},
        .targetType = target, .targetLabel = label, .target = makeTarget<TypedControlReference<Bar>>,
        .createWithActions = [](const FormItem& item, FormEvent fire, const FormActions& actions) {
            return std::make_unique<Bar>(item, fire, actions);
        }};
}
}

ControlType menuBarType() {
    return barType<glw::MenuBar>("MenuBar", "FormMenuBar", "Menu Bar",
        fg::Json::parse(R"([{"text":"&File","items":[{"id":"open","text":"&Open"}]}])"));
}

ControlType toolBarType() {
    return barType<glw::ToolBar>("ToolBar", "FormToolBar", "Toolbar",
        fg::Json::parse(R"([{"kind":"action","id":"open","text":"Open"}])"));
}
} // namespace controls
} // namespace flowgui
