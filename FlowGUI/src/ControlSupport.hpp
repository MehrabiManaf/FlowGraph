// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Form.hpp"
#include <GLWidgets/Charts/Chart.hpp>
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

// Shared identity for a logical control. Only the UI thread accesses the widget
// and tree. Logic can check liveness without synchronizing with the UI queue.
struct ControlBinding {
    explicit ControlBinding(glw::Widget& view) : widget(&view) {}
    glw::Widget* widget;
    std::atomic<bool> alive{true};
    std::weak_ptr<ControlBinding> parent;
    std::vector<std::shared_ptr<ControlBinding>> children;

    void invalidate() {
        alive.store(false);
        widget = nullptr;
        for (auto& child : children) child->invalidate();
        children.clear();
    }
};
using Binding = std::shared_ptr<ControlBinding>;

// Unlike chart value assignments, text appends must keep every block in order.
struct TextAppend {
    std::int64_t batchSize;
    std::function<void()> apply;
    void operator()() const { apply(); }
};

// A path assignment can share a UI turn with adjacent assignments. Dispatchers
// without batching support simply apply it as a normal widget command.
struct PartUpdate {
    using Path = std::vector<std::string>;
    struct Assignment { Path path; double value; std::size_t sequence; };
    using Values = std::vector<Assignment>;
    Binding binding;
    Path path;
    double value;
    void (*apply)(glw::Widget&, const Values&);
    void operator()() const { if (binding->widget) apply(*binding->widget, {{path, value, 1}}); }
};

// Refreshes only read the latest shared value. They do not observe or
// modify other controls, so they need not split a batch of chart writes.
struct ValueRefresh {
    Binding binding;
    void (*apply)(glw::Widget&);
    void operator()() const { if (binding->widget) apply(*binding->widget); }
};

class ControlReference {
public:
    ControlReference(glw::Widget& widget, UiDispatch dispatch, std::string label)
        : binding_(std::make_shared<ControlBinding>(widget)), dispatch_(std::move(dispatch)), label_(std::move(label)) {}

    const std::string& label() const { return label_; }
    const Binding& binding() const { return binding_; }
    const UiDispatch& dispatch() const { return dispatch_; }
    bool valid() const { return binding_->alive.load(); }
    void requireValid() const {
        if (!valid()) throw fg::ScriptError("Control is no longer available: " + label_);
    }

    template<class Gauge> void setGauge(double value) const {
        requireValid();
        dispatch_(PartUpdate{binding_, {}, value, [](glw::Widget& widget, const PartUpdate::Values& values) {
            static_cast<Gauge&>(widget).setValue(values.back().value);
        }});
    }

    template<class Chart> void setPart(PartUpdate::Path path, double value) const {
        requireValid();
        dispatch_(PartUpdate{binding_, std::move(path), value, [](glw::Widget& widget, const PartUpdate::Values& values) {
            static_cast<Chart&>(widget).setPartValues(values);
        }});
    }

    template<class Widget, class Apply> void update(Apply apply) const {
        requireValid();
        dispatch_([binding = binding_, apply = std::move(apply)]() mutable {
            if (binding->widget) apply(static_cast<Widget&>(*binding->widget));
        });
    }
protected:
    template<class Widget> void refreshValue() const {
        requireValid();
        dispatch_(ValueRefresh{binding_, [](glw::Widget& view) { static_cast<Widget&>(view).applyValue(); }});
    }
private:
    Binding binding_;
    UiDispatch dispatch_;
    std::string label_;
};

template<class Widget> struct TypedControlReference : ControlReference { using ControlReference::ControlReference; };

template<class Reference>
fg::Value makeTarget(fg::Registry& registry, const FormItem& item, glw::Widget& widget, const UiDispatch& dispatch) {
    return registry.wrap(std::make_shared<Reference>(widget, dispatch, item.displayTitle()));
}

// Older files store the receiver in the function name. Resolve it against the event source just like a Target pin.
inline void legacyUpdate(const std::string& id, glw::Widget* widget, const UiDispatch& dispatch,
                         std::function<void(glw::Widget&)> apply) {
    if (widget) {
        dispatch([widget, apply = std::move(apply)] { apply(*widget); });
        return;
    }
    auto* vm = fg::currentInstance();
    if (!vm || !vm->userData()) throw fg::ScriptError("Missing form for " + id);
    auto value = static_cast<const FormBindings*>(vm->userData())->target(id);
    auto ref = vm->registry().unwrap<ControlReference>(value);
    if (!ref) throw fg::ScriptError("Invalid control: " + id);
    ref->update<glw::Widget>(std::move(apply));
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
        registry.addFunction(legacyId + "." + name, [key = legacyId, widget = widget, dispatch = dispatch, apply](Args... args) {
            legacyUpdate(key, widget, dispatch, [apply, ... args = std::move(args)](glw::Widget& view) mutable {
                apply(static_cast<Widget&>(view), std::move(args)...);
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
        registry.addFunction(legacyId + "." + name, [key = legacyId, widget = widget, dispatch = dispatch, convert, apply](Args... args) {
            auto data = convert(std::move(args)...);
            legacyUpdate(key, widget, dispatch, [apply, data = std::move(data)](glw::Widget& view) mutable {
                apply(static_cast<Widget&>(view), std::move(data));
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
        target.requireValid();
        target.dispatch()([binding = target.binding(), function = std::move(function), result]() mutable {
            try {
                if (!binding->widget) throw fg::ScriptError("Control was removed before the operation completed.");
                auto& view = static_cast<Widget&>(*binding->widget);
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

template<class Chart> void registerChartCommands(Commands<Chart>& commands) {
    commands.add("Set Title", {"Title"}, +[](Chart& chart, std::string title) { chart.setTitle(glw::LocalizedText(std::move(title))); });
    commands.add("Set Legend Visible", {"Visible"}, +[](Chart& chart, bool visible) { chart.setLegendVisible(visible); });
}

std::string rgbText(const glw::Color& color);
std::optional<glw::Color> parseColor(std::string_view text);
std::vector<ControlType::Property> chartProperties(std::initializer_list<ControlType::Property> extra);
void configureChart(glw::Chart& chart, const ControlSettings& props);
class ComponentView final : public glw::Widget {
public:
    std::function<void(std::string)> send;

    glw::Size leastSize() const override {
        if (children().empty()) return Widget::leastSize();
        // The default single-child container measures its child but does not
        // propagate the child's minimum to the containing layout.
        const auto child = children().front()->minimumLayoutSize();
        return {std::max(minimumSize().width, std::min(maximumSize().width, child.width)),
                std::max(minimumSize().height, std::min(maximumSize().height, child.height))};
    }
};
ControlType buttonType();
ControlType labelType();
ControlType lineEditType();
ControlType checkBoxType();
void registerStackCommands(fg::Registry&);
ControlType componentType();
ControlType canvasType();
ControlType gaugeType();
ControlType sparklineType();
ControlType scatterType();
ControlType heatMapType();
ControlType histogramType();
ControlType dateEditType();
ControlType timeEditType();
ControlType colorPickerType();
void registerDialogs(fg::Registry&);
void registerActions(fg::Registry&);
ControlType toolBarType();
ControlType menuBarType();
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
const ControlType& splitterType();
const ControlType& groupBoxType();
ControlType statusBarType();
ControlType textEditType();
ControlType listViewType();
ControlType treeViewType();
}
