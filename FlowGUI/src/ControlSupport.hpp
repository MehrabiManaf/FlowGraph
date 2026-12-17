// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Form.hpp"
#include <algorithm>
#include <future>
#include <utility>

namespace flowgui::controls {
inline void emit(const FormEvent& fire, std::string_view name, std::vector<fg::Value> args = {}) {
    if (fire) fire(name, std::move(args));
}

class ControlSettings {
public:
    explicit ControlSettings(const FormItem& item)
        : values_(item.control()->properties), fields_(findControl(standardControls(), item.control()->type).properties) {}

    const fg::Json& operator[](const char* key) const {
        const auto& stored = values_[key];
        if (!stored.isNull()) return stored;
        const auto field = std::ranges::find_if(fields_, [key](const auto& value) { return std::string_view(value.key) == key; });
        return field != fields_.end() ? field->initial : stored;
    }
private:
    const fg::Json& values_;
    const std::vector<ControlType::Property>& fields_;
};

// A path assignment can share a UI turn with adjacent assignments. Dispatchers
// without batching support simply apply it as a normal widget command.
struct PartUpdate {
    using Path = std::vector<std::string>;
    struct Assignment { Path path; double value; std::size_t sequence; };
    using Values = std::vector<Assignment>;
    glw::Widget* widget;
    Path path;
    double value;
    void (*apply)(glw::Widget&, const Values&);
    void operator()() const { apply(*widget, {{path, value, 1}}); }
};

// Refreshes only read the latest shared value. They do not observe or
// modify other controls, so they need not split a batch of chart writes.
struct ValueRefresh {
    glw::Widget* widget;
    void (*apply)(glw::Widget&);
    void operator()() const { apply(*widget); }
};

class ControlReference {
public:
    ControlReference(glw::Widget& widget, UiDispatch dispatch, std::string label)
        : widget_(&widget), dispatch_(std::move(dispatch)), label_(std::move(label)) {}

    const std::string& label() const { return label_; }

    template<class Chart> void setPart(PartUpdate::Path path, double value) const {
        dispatch_(PartUpdate{widget_, std::move(path), value, [](glw::Widget& widget, const PartUpdate::Values& values) {
            static_cast<Chart&>(widget).setPartValues(values);
        }});
    }

    template<class Widget, class Apply> void update(Apply apply) const {
        dispatch_([widget = widget_, apply = std::move(apply)]() mutable { apply(static_cast<Widget&>(*widget)); });
    }
protected:
    template<class Widget> void refreshValue() const {
        dispatch_(ValueRefresh{widget_, [](glw::Widget& view) { static_cast<Widget&>(view).applyValue(); }});
    }
private:
    glw::Widget* widget_;
    UiDispatch dispatch_;
    std::string label_;
};

template<class Widget> struct TypedControlReference : ControlReference { using ControlReference::ControlReference; };

template<class Reference>
fg::Value makeTarget(fg::Registry& registry, const FormItem& item, glw::Widget& widget, const UiDispatch& dispatch) {
    return registry.wrap(std::make_shared<Reference>(widget, dispatch, item.displayTitle()));
}

template<class Widget, class Target = TypedControlReference<Widget>> struct Commands {
    fg::Registry& registry;
    const std::string& legacyId;
    glw::Widget* widget;
    const UiDispatch& dispatch;
    std::optional<fg::ClassBuilder<Target>> methods;

    Commands(fg::Registry& registry, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch,
             const char* type, const char* category = "UI")
        : registry(registry), legacyId(id), widget(widget), dispatch(dispatch) {
        if (legacyId.empty()) {
            methods.emplace(registry.registerClass<Target>(type, category));
            methods->template base<ControlReference>().toString([](const Target& target) { return target.label(); });
        }
    }

    template<class... Args>
    void add(const char* name, std::vector<std::string> pins, void (*apply)(Widget&, Args...)) {
        if (methods) {
            methods->method(name, [apply](Target& target, Args... args) {
                target.template update<Widget>([apply, ... args = std::move(args)](Widget& view) mutable {
                    apply(view, std::move(args)...);
                });
            }, std::move(pins));
            return;
        }
        registry.addFunction(legacyId + "." + name, [widget = widget, dispatch = dispatch, apply](Args... args) {
            if (widget) dispatch([widget, apply, ... args = std::move(args)]() mutable {
                apply(static_cast<Widget&>(*widget), std::move(args)...);
            });
        }, std::move(pins)).userCreatable = false;
    }

    // Convert and validate on the script thread; enqueue only the widget update.
    template<class... Args, class Data>
    void validated(const char* name, std::vector<std::string> pins, Data (*convert)(Args...), void (*apply)(Widget&, Data)) {
        if (methods) {
            methods->method(name, [convert, apply](Target& target, Args... args) {
                auto data = convert(std::move(args)...);
                target.template update<Widget>([apply, data = std::move(data)](Widget& view) mutable {
                    apply(view, std::move(data));
                });
            }, std::move(pins));
            return;
        }
        registry.addFunction(legacyId + "." + name, [widget = widget, dispatch = dispatch, convert, apply](Args... args) {
            auto data = convert(std::move(args)...);
            if (widget) dispatch([widget, apply, data = std::move(data)]() mutable {
                apply(static_cast<Widget&>(*widget), std::move(data));
            });
        }, std::move(pins)).userCreatable = false;
    }

    template<class Result, class... Args>
    void read(const char* name, std::vector<std::string> pins, Result (*query)(const Widget&, Args...), const char* doc = "") {
        if (!methods) return;
        methods->method(name, [query](const Target& target, Args... args) {
            return invokeOnUi<Result>(target, [query, ... args = std::move(args)](const Widget& view) mutable {
                return query(view, std::move(args)...);
            });
        }, std::move(pins)).describe(doc);
    }

    // An update whose arguments must be checked against the live widget.
    template<class... Args>
    void change(const char* name, std::vector<std::string> pins, void (*apply)(Widget&, Args...), const char* doc) {
        if (!methods) return;
        methods->method(name, [apply](Target& target, Args... args) {
            return invokeOnUi<void>(target, [apply, ... args = std::move(args)](Widget& view) mutable {
                apply(view, std::move(args)...);
            });
        }, std::move(pins)).describe(doc);
    }

    template<class Result, class Function>
    static std::future<Result> invokeOnUi(const Target& target, Function function) {
        auto result = std::make_shared<std::promise<Result>>();
        auto future = result->get_future();
        // The UI queue also orders this operation after any preceding posted widget updates.
        target.template update<Widget>([function = std::move(function), result](Widget& view) mutable {
            try {
                if constexpr (std::is_void_v<Result>) {
                    function(view);
                    result->set_value();
                } else {
                    result->set_value(function(view));
                }
            } catch (...) {
                result->set_exception(std::current_exception());
            }
        });
        return future;
    }
};

void registerDialogs(fg::Registry&);
ControlType comboBoxType();
ControlType spinBoxType();
ControlType progressBarType();
ControlType sliderType();
ControlType radioButtonType();
ControlType imageType();
ControlType spacerType();
ControlType separatorType();
ControlType tableViewType();
const ControlType& tabViewType();
ControlType textEditType();
ControlType listViewType();
ControlType treeViewType();
}
