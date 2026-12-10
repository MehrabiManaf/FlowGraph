// SPDX-License-Identifier: GPL-3.0-only
#include "Form.hpp"
#include "FormLayoutView.hpp"

#include <GLWidgets/Charts/BarChart.hpp>
#include <GLWidgets/Charts/LineChart.hpp>
#include <GLWidgets/Charts/PieChart.hpp>
#include <GLWidgets/Charts/TreeMap.hpp>
#include <GLWidgets/Widgets/Button.hpp>
#include <GLWidgets/Widgets/CheckBox.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/LineEdit.hpp>
#include <GLWidgets/Widgets/MenuBar.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <future>
#include <iterator>
#include <map>
#include <mutex>
#include <random>
#include <ranges>
#include <set>

namespace flowgui {
namespace {

using Points = std::vector<std::shared_ptr<const glw::ChartPoint>>;

struct Slice {
    std::string id, label;
    double value = 0;
    std::string color, parent;
};
using Slices = std::vector<std::shared_ptr<const Slice>>;
struct Tile { Slice part; };
using Tiles = std::vector<std::shared_ptr<const Tile>>;

class BindingSource {
public:
    explicit BindingSource(fg::Registry& reg) : reg_(reg), old_(reg.source()) { reg_.beginSource(controlBindingSource); }
    ~BindingSource() { reg_.beginSource(old_); }
private:
    fg::Registry& reg_;
    std::string old_;
};

std::optional<glw::Color> parseColor(std::string_view text) {
    if (text.empty()) return {};
    if (text.front() == '#') text.remove_prefix(1);
    unsigned value = 0;
    const auto last = text.data() + text.size();
    const auto [end, error] = std::from_chars(text.data(), last, value, 16);
    if (text.size() != 6 || error != std::errc{} || end != last) throw fg::ScriptError("Use a color in #RRGGBB format.");
    return glw::Color{float((value >> 16) & 255) / 255, float((value >> 8) & 255) / 255, float(value & 255) / 255};
}

constexpr std::string_view themeColorPrefix = "theme:";

struct ChartColor {
    std::optional<glw::Color> fixed;
    std::optional<std::size_t> themeIndex;
};

ChartColor parseChartColor(std::string_view text) {
    if (!text.starts_with(themeColorPrefix)) return {.fixed = parseColor(text)};
    text.remove_prefix(themeColorPrefix.size());
    std::size_t index = 0;
    const auto last = text.data() + text.size();
    const auto [end, error] = std::from_chars(text.data(), last, index);
    if (error != std::errc{} || end != last) throw fg::ScriptError("Use a theme color in the form theme:0.");
    return {.themeIndex = index};
}

std::string rgbText(const glw::Color& color) {
    constexpr std::string_view digits = "0123456789ABCDEF";
    std::string text = "#";
    text.reserve(7);
    for (const auto channel : {color.r, color.g, color.b}) {
        const auto byte = static_cast<unsigned>(std::lround(std::clamp(channel, 0.0f, 1.0f) * 255.0f));
        text.push_back(digits[byte >> 4]);
        text.push_back(digits[byte & 15]);
    }
    return text;
}

const FormBindings::ChartPalette& defaultChartPalette() {
    static const auto palette = glw::Theme::dark().chart.series;
    return palette;
}

std::optional<glw::Color> resolveColor(const ChartColor& color, const glw::UiContext* ui) {
    if (!color.themeIndex) return color.fixed;
    const auto& palette = ui ? ui->theme.chart.series : defaultChartPalette();
    return palette[*color.themeIndex % palette.size()];
}

void registerPaletteColor(fg::Registry& registry, bool random) {
    const std::string title = random ? "Random Theme Color" : "Theme Color";
    fg::NodeDef node;
    node.id = "fn:Charts." + title;
    node.title = title;
    node.category = "Charts";
    node.pure = true;
    node.style = fg::NodeStyle::Pure;
    node.doc = random ? "Chooses a color from the active theme palette and returns its RGB value as #RRGGBB."
                      : "Returns the RGB value (#RRGGBB) at a zero-based index in the active theme palette. The index wraps.";
    if (!random) node.pins.push_back(fg::dataIn("Index", "int"));
    node.pins.push_back(fg::dataOut("Color", "string"));
    node.run = [random](fg::NodeCtx& context) {
        const auto* bindings = static_cast<const FormBindings*>(context.instance().userData());
        const auto snapshot = bindings ? bindings->chartPalette.load() : nullptr;
        const auto& colors = snapshot ? *snapshot : defaultChartPalette();
        std::size_t index;
        if (random) {
            static thread_local std::mt19937 engine(std::random_device{}());
            index = std::uniform_int_distribution<std::size_t>(0, colors.size() - 1)(engine);
        } else {
            const auto value = context.inInt(0);
            if (value < 0) throw fg::ScriptError("Theme color index must be nonnegative.");
            index = static_cast<std::size_t>(value % static_cast<std::int64_t>(colors.size()));
        }
        context.out(0, rgbText(colors[index]));
    };
    registry.addNode(std::move(node));
}

void emit(const FormEvent& fire, std::string_view name, std::vector<fg::Value> args = {}) {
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

double finite(double value) {
    if (!std::isfinite(value)) throw fg::ScriptError("Chart coordinates and values must be finite.");
    return value;
}

std::string checkedLevelName(std::string name) {
    if (name.empty() || name.find_first_of("\x1d\x1e\x1f") != std::string::npos)
        throw fg::ScriptError("Each chart level needs a nonempty name.");
    return name;
}

std::vector<glw::ChartPoint> numberedPoints(const std::vector<double>& values) {
    std::vector<glw::ChartPoint> points;
    points.reserve(values.size());
    for (double y : values) points.push_back({double(points.size()), finite(y)});
    return points;
}

std::vector<glw::ChartPoint> chartPoints(const Points& values) {
    std::vector<glw::ChartPoint> points;
    points.reserve(values.size());
    for (const auto& point : values) {
        if (!point) throw fg::ScriptError("A chart point is missing.");
        points.push_back({finite(point->x), finite(point->y)});
    }
    return points;
}

template<class Part, class Make>
std::vector<Part> buildChartTree(const std::vector<Slice>& slices, Make make) {
    std::set<std::string> ids;
    std::map<std::string, std::vector<const Slice*>> groups;
    for (const auto& slice : slices) {
        if (slice.id.empty() || slice.id.find_first_of("\x1d\x1e\x1f") != std::string::npos || !ids.insert(slice.id).second)
            throw fg::ScriptError("Each chart item needs a unique, nonempty key.");
        groups[slice.parent].push_back(&slice);
    }
    std::size_t built = 0;
    const auto build = [&](const auto& self, const std::string& parent, int depth) -> std::vector<Part> {
        const auto group = groups.find(parent);
        if (group == groups.end()) return {};
        if (depth == Form::maxDepth) throw fg::ScriptError("Chart nesting is too deep.");
        std::vector<Part> result;
        result.reserve(group->second.size());
        for (const auto* slice : group->second) {
            ++built;
            result.push_back(make(*slice, self(self, slice->id, depth + 1)));
        }
        return result;
    };
    auto result = build(build, "", 0);
    if (built != slices.size()) throw fg::ScriptError("Check the parent keys for missing parents or cycles.");
    return result;
}

std::vector<glw::PieSlice> pieTree(const std::vector<Slice>& slices) {
    return buildChartTree<glw::PieSlice>(slices, [](const Slice& slice, std::vector<glw::PieSlice> children) {
        const auto color = parseChartColor(slice.color);
        return glw::PieSlice{.label = glw::LocalizedText(slice.label), .value = finite(slice.value),
                             .color = color.fixed, .children = std::move(children), .id = slice.id,
                             .themeColorIndex = color.themeIndex};
    });
}

template<class PaletteColor>
std::vector<glw::TreeMapNode> tileTree(const std::vector<Slice>& parts, PaletteColor paletteColor) {
    return buildChartTree<glw::TreeMapNode>(parts, [paletteColor](const Slice& part, std::vector<glw::TreeMapNode> children) {
        const auto color = parseChartColor(part.color);
        return glw::TreeMapNode{.label = glw::LocalizedText(part.label), .value = finite(part.value),
                                .color = color.themeIndex ? paletteColor(*color.themeIndex) : color.fixed,
                                .children = std::move(children)};
    });
}

using NamedValues = std::vector<std::pair<std::string, double>>;

void applyNamedValues(std::vector<Slice>& parts, const NamedValues& values) {
    for (const auto& [key, value] : values) {
        const auto found = std::ranges::find(parts, key, &Slice::id);
        if (found == parts.end()) parts.push_back({key, key, value, {}, {}});
        else found->value = value;
    }
}

std::vector<Slice> chartParts(const fg::Json& rows) {
    std::vector<Slice> parts;
    for (const auto& row : rows.items())
        parts.push_back({row["id"].asString(), row["label"].asString(), row["value"].asFloat(1),
                         row["color"].asString(), row["parent"].asString()});
    return parts;
}

Slice& ensureChartPath(std::vector<Slice>& parts, std::span<const std::string> path) {
    std::string parent;
    Slice* part = nullptr;
    for (const auto& name : path) {
        const auto matches = [&](auto member) {
            return std::ranges::find_if(parts, [&](const Slice& slice) { return slice.parent == parent && slice.*member == name; });
        };
        auto found = matches(&Slice::id);
        if (found == parts.end()) found = matches(&Slice::label);
        if (found == parts.end()) {
            std::string id = name;
            for (int suffix = 2; std::ranges::find(parts, id, &Slice::id) != parts.end(); ++suffix)
                id = name + "#" + std::to_string(suffix);
            parts.push_back({std::move(id), name, 0, {}, parent});
            found = std::prev(parts.end());
        }
        part = &*found;
        parent = part->id;
    }
    return *part;
}

class FormButton final : public glw::Button {
public:
    FormButton(const FormItem& item, FormEvent fire)
        : Button(glw::LocalizedText(item.title), [fire] { emit(fire, "Clicked"); }), fire_(std::move(fire)) {
        const ControlSettings props(item);
        setToolTip(glw::LocalizedText(props["tooltip"].asString()));
        setEnabled(props["enabled"].asBool());
        appearance_ = std::clamp<std::int64_t>(props["appearance"].asInt(), 0, 3);
        accent_ = parseChartColor(props["color"].asString());
        auto icon = resourceIcon(item.control()->properties["icon"]);
        if (!icon.empty()) {
            class ButtonIcon final : public glw::Widget {
            public:
                explicit ButtonIcon(glw::Icon image) : image_(std::move(image)) {
                    setMinimumSize({16, 16});
                    setSizePolicy(glw::SizePolicy::Fixed, glw::SizePolicy::Fixed);
                    setAlignment(glw::Alignment::Center, glw::Alignment::Center);
                    setHitTestVisible(false);
                }
            private:
                void paint(glw::PaintContext& context) override {
                    const auto& palette = context.ui.theme.palette;
                    image_.draw(context, {0, 0, size().width, size().height},
                                enabledInTree() ? palette.text : palette.disabledText);
                }
                glw::Icon image_;
            };
            setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Horizontal, 6.0f));
            addChild(std::make_unique<ButtonIcon>(std::move(icon)), 0);
        }
    }
    void setAccent(ChartColor color) {
        appearance_ = color.fixed || color.themeIndex ? 3 : 0;
        accent_ = color;
        updateStyle();
    }
private:
    void onRootChanged() override { Button::onRootChanged(); updateStyle(); }
    void onStyleChanged() override { Button::onStyleChanged(); updateStyle(); }
    void updateStyle() {
        const auto* ui = context();
        const auto custom = resolveColor(accent_, ui);
        if (!ui || appearance_ == 0 || (appearance_ == 3 && !custom)) { setStyle({}); return; }
        const glw::Color accent = appearance_ == 1 ? ui->theme.palette.accent :
            appearance_ == 2 ? glw::Color{0.82f, 0.48f, 0.13f} : *custom;
        auto style = ui->theme.button;
        const glw::Color white{1, 1, 1}, black{0, 0, 0};
        const auto ink = [&](glw::Color background) { return glw::relativeLuminance(background) > .179f ? black : white; };
        style.background.normal = accent;
        style.background.hovered = glw::mix(accent, white, .12f);
        style.background.pressed = glw::mix(accent, black, .15f);
        style.text.normal = ink(accent);
        style.text.hovered = ink(*style.background.hovered);
        style.text.pressed = ink(*style.background.pressed);
        style.text.focused = style.text.normal;
        setStyle(std::move(style));
    }
    void onMouse(glw::MouseEvent& event) override {
        if (event.button == glw::platform::MouseButton::Left && event.type == glw::MouseEventType::Press) {
            mousePressed_ = true;
            emit(fire_, "Pressed");
        } else if (event.button == glw::platform::MouseButton::Left && event.type == glw::MouseEventType::Release && mousePressed_) {
            mousePressed_ = false;
            emit(fire_, "Released");
        }
        Button::onMouse(event);
    }
    void onKey(glw::KeyEvent& event) override {
        if (event.key == glw::platform::Key::Enter || event.key == glw::platform::Key::Space) {
            if (event.pressed && !event.repeat && !keyPressed_) {
                keyPressed_ = event.key;
                emit(fire_, "Pressed");
            } else if (!event.pressed && keyPressed_ == event.key) {
                keyPressed_.reset();
                emit(fire_, "Released");
            }
        }
        Button::onKey(event);
    }
    void onFocusChanged(bool focused) override {
        if (!focused && keyPressed_) { keyPressed_.reset(); emit(fire_, "Released"); }
        Button::onFocusChanged(focused);
    }
    FormEvent fire_;
    ChartColor accent_;
    std::optional<glw::platform::Key> keyPressed_;
    std::int64_t appearance_ = 0;
    bool mousePressed_ = false;
};

template<class Value>
class ControlValue {
public:
    explicit ControlValue(Value initial) : value_(std::move(initial)) {}
    Value read() const {
        std::lock_guard lock(mutex_);
        return value_;
    }
    void write(Value value) {
        std::lock_guard lock(mutex_);
        value_ = std::move(value);
    }
private:
    mutable std::mutex mutex_;
    Value value_;
};

template<class Widget, class Value>
class ValueWidget : public Widget {
public:
    using ValueType = Value;
    ValueWidget(typename Widget::Props props, Value initial)
        : Widget(std::move(props)), value_(std::make_shared<ControlValue<Value>>(std::move(initial))) {}
    const std::shared_ptr<ControlValue<Value>>& valueState() const { return value_; }
    static Value normalizeValue(Value value) { return value; }
private:
    std::shared_ptr<ControlValue<Value>> value_;
};

class FormLabel final : public ValueWidget<glw::Label, std::string> {
public:
    explicit FormLabel(const FormItem& item)
        : ValueWidget(props(item), item.title) {
        setHitTestVisible(true);
        setToolTip(glw::LocalizedText(ControlSettings(item)["tooltip"].asString()));
        setTextColor(parseChartColor(ControlSettings(item)["color"].asString()));
    }
    void setTextColor(ChartColor color) { color_ = color; applyColor(); }
    void applyValue() { setText(glw::LocalizedText(valueState()->read())); }
    void setCaption(const std::string& text) {
        valueState()->write(text);
        applyValue();
    }
private:
    void onStyleChanged() override { Label::onStyleChanged(); applyColor(); }
    void onRootChanged() override { Label::onRootChanged(); applyColor(); }
    void applyColor() { setColor(resolveColor(color_, context())); }
    ChartColor color_;

    static Props props(const FormItem& item) {
        const ControlSettings settings(item);
        constexpr glw::text::TextAlignment alignments[]{glw::text::TextAlignment::Start, glw::text::TextAlignment::Center,
                                                        glw::text::TextAlignment::End};
        return {.text = glw::LocalizedText(item.title),
                .fontSize = static_cast<float>(std::clamp(settings["fontSize"].asFloat(), 0.0, 96.0)),
                .alignment = alignments[std::clamp<std::int64_t>(settings["textAlignment"].asInt(), 0, 2)],
                .wrap = settings["wrap"].asBool()};
    }
};

class FormLineEdit final : public ValueWidget<glw::LineEdit, std::string> {
public:
    FormLineEdit(const ControlSettings& settings, const FormEvent& fire)
        : ValueWidget({.text = settings["text"].asString(), .placeholder = glw::LocalizedText(settings["placeholder"].asString())},
                      settings["text"].asString()) {
        valueState()->write(text());
        setToolTip(glw::LocalizedText(settings["tooltip"].asString()));
        setEnabled(settings["enabled"].asBool());
        setOnChanged([this, fire](const std::string& text) {
            valueState()->write(text);
            emit(fire, "Text Changed", {text});
        });
        if (fire) setOnSubmit([fire](const std::string& text) { emit(fire, "Submitted", {text}); });
    }
    static std::string normalizeValue(std::string value) {
        std::erase(value, '\r');
        std::ranges::replace(value, '\n', ' ');
        return value;
    }
    void applyValue() {
        auto value = valueState()->read();
        if (value != text()) setText(std::move(value));
    }
};

class FormCheckBox final : public ValueWidget<glw::CheckBox, bool> {
public:
    FormCheckBox(const FormItem& item, const ControlSettings& settings, const FormEvent& fire)
        : ValueWidget({.text = glw::LocalizedText(item.title), .checked = settings["checked"].asBool()},
                      settings["checked"].asBool()) {
        setToolTip(glw::LocalizedText(settings["tooltip"].asString()));
        setEnabled(settings["enabled"].asBool());
        setOnToggled([this, fire](bool value) {
            valueState()->write(value);
            emit(fire, "Toggled", {value});
        });
    }
    void applyValue() { setChecked(valueState()->read()); }
};

class FormMenuBar final : public glw::MenuBar {
public:
    FormMenuBar(const FormItem& item, const FormEvent& fire) {
        setAlignment(glw::Alignment::Stretch, glw::Alignment::Start);
        const ControlSettings settings(item);
        std::vector<glw::MenuItem> menus;
        for (const auto& menu : settings["menus"].items())
            menus.push_back({.text = glw::LocalizedText(menu["text"].asString()), .items = readItems(menu["items"], fire, 1)});
        setMenus(std::move(menus));
    }

    void setActionEnabled(const std::string& key, bool enabled) {
        if (const auto it = actions_.find(key); it != actions_.end()) it->second->setEnabled(enabled);
    }
    void setActionChecked(const std::string& key, bool checked) {
        if (const auto it = actions_.find(key); it != actions_.end() && it->second->checkable()) it->second->setChecked(checked);
    }

private:
    std::vector<glw::MenuItem> readItems(const fg::Json& entries, const FormEvent& fire, int depth) {
        if (depth > Form::maxDepth) throw fg::ScriptError("Menu nesting is too deep.");
        std::vector<glw::MenuItem> items;
        for (const auto& item : entries.items()) {
            const auto kind = item["kind"].asString("action");
            const glw::LocalizedText text(item["text"].asString());
            if (kind == "separator") {
                items.push_back(glw::MenuItem::separatorItem());
            } else if (kind == "submenu") {
                items.push_back({.text = text, .enabled = item["enabled"].asBool(true),
                                 .items = readItems(item["items"], fire, depth + 1), .icon = resourceIcon(item["icon"])});
            } else {
                const auto key = item["id"].asString();
                auto action = std::make_shared<glw::Action>(text);
                if (key.empty() || !actions_.emplace(key, action).second)
                    throw fg::ScriptError("Each menu action needs a unique, nonempty key.");
                action->setEnabled(item["enabled"].asBool(true));
                action->setIcon(resourceIcon(item["icon"]));
                action->setCheckable(item["checkable"].asBool());
                action->setChecked(action->checkable() && item["checked"].asBool());
                if (fire) action->setOnTriggered([fire, key, weak = std::weak_ptr(action)] {
                    if (const auto current = weak.lock()) emit(fire, "Action Triggered", {key, current->checked()});
                });
                items.push_back({.action = std::move(action)});
            }
        }
        return items;
    }
    std::map<std::string, std::shared_ptr<glw::Action>> actions_;
};

class ControlReference {
public:
    ControlReference(glw::Widget& widget, UiDispatch dispatch, std::string label)
        : widget_(&widget), dispatch_(std::move(dispatch)), label_(std::move(label)) {}

    const std::string& label() const { return label_; }

    template<class Widget, class Apply> void update(Apply apply) const {
        dispatch_([widget = widget_, apply = std::move(apply)]() mutable { apply(static_cast<Widget&>(*widget)); });
    }
private:
    glw::Widget* widget_;
    UiDispatch dispatch_;
    std::string label_;
};

template<class Widget> struct TypedControlReference : ControlReference { using ControlReference::ControlReference; };

template<class Widget>
class ValueReference : public ControlReference {
public:
    using Value = typename Widget::ValueType;
    ValueReference(glw::Widget& widget, UiDispatch dispatch, std::string label)
        : ControlReference(widget, std::move(dispatch), std::move(label)),
          value_(static_cast<Widget&>(widget).valueState()) {}

    Value read() const { return value_->read(); }
    void write(Value value) {
        // A following Logic node can read the new value before the UI applies it.
        value_->write(Widget::normalizeValue(std::move(value)));
        update<Widget>([](Widget& view) { view.applyValue(); });
    }
private:
    std::shared_ptr<ControlValue<Value>> value_;
};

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
            auto result = std::make_shared<std::promise<Result>>();
            auto ready = result->get_future();
            // Read on the UI thread, after any widget updates queued by preceding nodes.
            target.template update<Widget>([query, result, ... args = std::move(args)](const Widget& view) mutable {
                try { result->set_value(query(view, std::move(args)...)); }
                catch (...) { result->set_exception(std::current_exception()); }
            });
            return ready;
        }, std::move(pins)).describe(doc);
    }
};

std::size_t chartIndex(std::int64_t index, std::size_t count, const char* message) {
    if (index < 0 || static_cast<std::uint64_t>(index) >= count) throw fg::ScriptError(message);
    return static_cast<std::size_t>(index);
}

double partValue(const std::vector<Slice>& parts, const std::string& id) {
    const auto item = std::ranges::find(parts, id, &Slice::id);
    if (item == parts.end()) throw fg::ScriptError("Chart item not found: " + id);
    return item->value;
}

std::vector<std::string> partKeys(const std::vector<Slice>& parts) {
    std::vector<std::string> keys;
    keys.reserve(parts.size());
    for (const auto& part : parts) keys.push_back(part.id);
    return keys;
}

void bindLegacyVisibility(fg::Registry& registry, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
    registry.addFunction(id + ".Set Visible", [widget, dispatch](bool visible) {
        if (widget) dispatch([widget, visible] { widget->setVisible(visible); });
    }, {"Visible"}).userCreatable = false;
}

std::vector<ControlType::Property> chartProperties(std::initializer_list<ControlType::Property> extra) {
    std::vector<ControlType::Property> properties{
        {"titleLocation", "Title location", 0, {"Top", "Bottom"}},
        {"titleAlignment", "Title alignment", 0, {"Start", "Center", "End"}},
        {"legend", "Show Legend", true},
        {"legendLocation", "Legend location", 0, {"Top", "Bottom", "Start side", "End side"}},
        {"legendAlignment", "Legend alignment", 0, {"Start", "Center", "End"}}
    };
    properties.insert(properties.end(), extra.begin(), extra.end());
    return properties;
}

void configureChart(glw::Chart& chart, const ControlSettings& props) {
    constexpr glw::Alignment alignments[]{glw::Alignment::Start, glw::Alignment::Center, glw::Alignment::End};
    const auto alignment = [&](const char* key) {
        return alignments[std::clamp<std::int64_t>(props[key].asInt(), 0, 2)];
    };
    chart.setStretch(1);
    chart.setMinimumSize({150, 100});
    chart.setTitlePlacement(static_cast<glw::Chart::TitleLocation>(std::clamp<std::int64_t>(props["titleLocation"].asInt(), 0, 1)),
                            alignment("titleAlignment"));
    chart.setLegendPlacement(static_cast<glw::Chart::LegendLocation>(std::clamp<std::int64_t>(props["legendLocation"].asInt(), 0, 3)),
                             alignment("legendAlignment"));
    chart.setLegendVisible(props["legend"].asBool());
}

class FormLineChart final : public glw::LineChart {
public:
    FormLineChart(const FormItem& item, const FormEvent& fire) : LineChart(chartProps(item)) {
        const ControlSettings props(item);
        configureChart(*this, props);
        for (const auto& row : props["series"].items()) {
            const auto id = row["id"].asString();
            if (id.empty() || find(id)) continue;
            const auto mode = row["mode"].asInt();
            const auto color = parseChartColor(row["color"].asString());
            auto& line = add(id, {.name = glw::LocalizedText(row["label"].asString(id)), .color = color.fixed,
                                  .area = mode == 1, .steps = mode == 2, .markers = row["markers"].asBool(true),
                                  .secondAxis = row["secondAxis"].asBool(),
                                  .capacity = static_cast<std::size_t>(std::clamp<std::int64_t>(row["capacity"].asInt(), 0, 1000000)),
                                  .themeColorIndex = color.themeIndex});
            std::vector<double> values;
            for (const auto& value : row["values"].items()) values.push_back(value.asFloat());
            line.append(numberedPoints(values));
        }
        if (fire) {
            setOnPointClicked([this, fire](const glw::LineSeries& series, glw::ChartPoint point) {
                const auto found = std::ranges::find(ids_, &series, &Entry::series);
                if (found != ids_.end()) emit(fire, "Point Clicked", {found->id, point.x, point.y});
            });
            setOnViewChanged([fire](glw::ChartRange x, glw::ChartRange y) {
                emit(fire, "View Changed", {x.low, x.high, y.low, y.high});
            });
        }
    }
    glw::LineSeries* find(std::string_view id) const {
        if (id.empty()) return ids_.empty() ? nullptr : ids_.front().series;
        const auto found = std::ranges::find(ids_, id, &Entry::id);
        return found == ids_.end() ? nullptr : found->series;
    }
    glw::LineSeries& ensure(const std::string& id) {
        if (auto* existing = find(id)) return *existing;
        return add(id.empty() ? "default" : id, {.name = glw::LocalizedText(id), .markers = true});
    }
    void remove(const std::string& id) {
        if (auto* existing = find(id)) {
            std::erase_if(ids_, [existing](const Entry& entry) { return entry.series == existing; });
            removeSeries(*existing);
        }
    }
    std::vector<std::string> keys() const {
        std::vector<std::string> keys;
        keys.reserve(ids_.size());
        for (const auto& entry : ids_) keys.push_back(entry.id);
        return keys;
    }
private:
    static Props chartProps(const FormItem& item) {
        const ControlSettings p(item);
        const auto range = [&](const char* minimum, const char* maximum) -> std::optional<glw::ChartRange> {
            const auto lo = p[minimum].asFloat(), hi = p[maximum].asFloat();
            if (std::isfinite(lo) && std::isfinite(hi) && lo < hi) return glw::ChartRange{lo, hi};
            return {};
        };
        return {.title = glw::LocalizedText(item.title), .xAxis = p["xAxis"].asInt() == 1 ? glw::ChartAxisKind::Time : glw::ChartAxisKind::Value,
                .window = std::max(0.0, p["window"].asFloat()),
                .yRange = p["yMode"].asInt() == 1 ? range("yMin", "yMax") : std::nullopt,
                .y2Range = p["y2Mode"].asInt() == 1 ? range("y2Min", "y2Max") : std::nullopt,
                .includeZero = p["zero"].asBool(), .logY = p["logY"].asBool()};
    }
    glw::LineSeries& add(std::string id, glw::LineSeries::Props props) {
        auto& line = addSeries(std::move(props));
        ids_.push_back({std::move(id), &line});
        return line;
    }
    struct Entry { std::string id; glw::LineSeries* series; };
    std::vector<Entry> ids_;
};

class FormBarChart final : public glw::BarChart {
public:
    explicit FormBarChart(const FormItem& item) {
        const ControlSettings props(item);
        configureChart(*this, props);
        setTitle(glw::LocalizedText(item.title));
        constexpr glw::BarLayout layouts[]{glw::BarLayout::Grouped, glw::BarLayout::Stacked, glw::BarLayout::Percent};
        setLayout(layouts[std::clamp<std::int64_t>(props["barLayout"].asInt(), 0, 2)]);
        setOrientation(props["orientation"].asInt() == 1 ? glw::Orientation::Horizontal : glw::Orientation::Vertical);
        std::vector<std::string> categories;
        for (const auto& category : props["categories"].items()) categories.push_back(category.asString());
        setLabels(std::move(categories));
        for (const auto& row : props["series"].items()) {
            const auto key = row["id"].asString();
            if (key.empty() || indexOf(key)) continue;
            add(key, row["label"].asString(key), parseColor(row["color"].asString()));
            std::vector<double> values;
            for (const auto& value : row["values"].items()) values.push_back(finite(value.asFloat()));
            setSeriesValues(key, std::move(values));
        }
    }

    void setLabels(std::vector<std::string> names) {
        std::vector<glw::LocalizedText> labels;
        labels.reserve(names.size());
        for (auto& name : names) labels.emplace_back(std::move(name));
        setCategories(std::move(labels));
    }

    void add(const std::string& key, std::string name, std::optional<glw::Color> color) {
        if (indexOf(key)) return;
        addSeries(glw::LocalizedText(name.empty() ? key : std::move(name)), color);
        keys_.push_back(key);
    }

    void setSeriesValues(const std::string& key, std::vector<double> values) {
        add(key, {}, {});
        while (categoryCount() < values.size()) appendCategory(glw::LocalizedText(std::to_string(categoryCount() + 1)));
        values.resize(categoryCount());
        setValues(*indexOf(key), values);
    }

    void addCategoryValue(std::string category, double value, std::string series) {
        if (series.empty()) series = keys_.empty() ? "Values" : keys_.front();
        add(series, {}, {});
        appendCategory(glw::LocalizedText(std::move(category)));
        setValue(*indexOf(series), categoryCount() - 1, value);
    }

    std::optional<std::size_t> indexOf(std::string_view key) const {
        const auto found = std::ranges::find(keys_, key);
        if (found == keys_.end()) return {};
        return static_cast<std::size_t>(found - keys_.begin());
    }

    const std::vector<std::string>& keys() const { return keys_; }

private:
    std::vector<std::string> keys_;
};

class FormPieChart final : public glw::PieChart {
public:
    FormPieChart(const FormItem& item, const FormEvent& fire) : PieChart(chartProps(item)) {
        const ControlSettings props(item);
        configureChart(*this, props);
        values_ = chartParts(props["slices"]);
        setSlices(pieTree(values_));
        if (fire) {
            setOnSliceClicked([this, fire](std::span<const std::size_t> path) {
                if (const auto* leaf = at(path)) emit(fire, "Slice Clicked", {leaf->id, leaf->label.source, leaf->value});
            });
            setOnDrillChanged([this, fire](std::span<const std::size_t> path) {
                const auto* part = at(path);
                auto keys = std::make_shared<fg::ArrayData>();
                for (std::size_t i = 1; i <= path.size(); ++i)
                    if (const auto* parent = at(path.first(i))) keys->items.emplace_back(parent->id);
                emit(fire, "Drill Changed", {part ? part->id : std::string{}, static_cast<std::int64_t>(path.size()), fg::Value(std::move(keys))});
            });
        }
    }
    void replace(std::vector<Slice> values, std::vector<glw::PieSlice> tree) {
        values_ = std::move(values);
        setSlices(std::move(tree));
    }
    void changeValue(const std::string& id, double value) {
        const auto found = std::ranges::find(values_, id, &Slice::id);
        if (found == values_.end()) {
            values_.push_back({id, id, value, {}, {}});
            setSlices(pieTree(values_));
            return;
        }
        if (found->value == value) return;
        found->value = value;
        if (found->parent.empty()) {
            for (std::size_t i = 0; i < sliceCount(); ++i) {
                if (slice(i).id == id) { setValue(i, value); return; }
            }
        }
        setSlices(pieTree(values_));
    }
    void setPartValue(std::span<const std::string> path, double value) {
        const auto count = values_.size();
        auto& part = ensureChartPath(values_, path);
        if (values_.size() != count) {
            part.value = value;
            setSlices(pieTree(values_));
        } else {
            changeValue(part.id, value);
        }
    }
    void changeValues(const NamedValues& values) {
        auto next = values_;
        applyNamedValues(next, values);
        auto tree = pieTree(next);
        replace(std::move(next), std::move(tree));
    }
    void drillTo(std::string id) {
        std::vector<std::string> keys;
        while (!id.empty()) {
            const auto found = std::ranges::find(values_, id, &Slice::id);
            if (found == values_.end()) return;
            keys.push_back(id);
            id = found->parent;
        }
        std::vector<std::size_t> path;
        const glw::PieSlice* part = nullptr;
        for (const auto& key : keys | std::views::reverse) {
            const auto n = part ? part->children.size() : sliceCount();
            const auto get = [&](std::size_t i) -> const glw::PieSlice& { return part ? part->children[i] : slice(i); };
            std::size_t i = 0;
            while (i < n && get(i).id != key) ++i;
            if (i == n) return;
            part = &get(i);
            path.push_back(i);
        }
        setFocus(std::move(path));
    }
    const std::vector<Slice>& parts() const { return values_; }
private:
    static Props chartProps(const FormItem& item) {
        const ControlSettings p(item);
        return {.title = glw::LocalizedText(item.title), .hole = float(std::clamp(p["hole"].asFloat(), 0.0, 90.0) / 100),
                .startAngle = float(p["angle"].asFloat()), .shares = p["shares"].asBool(),
                .totalLabel = glw::LocalizedText(p["totalLabel"].asString()),
                .rings = int(std::clamp<std::int64_t>(p["rings"].asInt(), 0, 6)),
                .top = std::size_t(std::clamp<std::int64_t>(p["top"].asInt(), 0, 1000))};
    }
    const glw::PieSlice* at(std::span<const std::size_t> path) const {
        const glw::PieSlice* part = nullptr;
        for (const auto i : path) {
            if (i >= (part ? part->children.size() : sliceCount())) return nullptr;
            part = part ? &part->children[i] : &slice(i);
        }
        return part;
    }
    std::vector<Slice> values_;
};

class FormTreeMap final : public glw::TreeMap {
public:
    FormTreeMap(const FormItem& item, const FormEvent& fire) {
        const ControlSettings props(item);
        configureChart(*this, props);
        setTitle(glw::LocalizedText(item.title));
        setDepth(static_cast<int>(std::clamp<std::int64_t>(props["depth"].asInt(2), 1, Form::maxDepth)));
        values_ = chartParts(props["tiles"]);
        updateTree();
        if (fire) setOnLeafClicked([this, fire](std::span<const std::size_t> path) {
            const Slice* selected = nullptr;
            auto keys = std::make_shared<fg::ArrayData>();
            for (auto index : path) {
                selected = partAt(selected ? std::string_view(selected->id) : std::string_view{}, index);
                if (!selected) return;
                keys->items.emplace_back(selected->id);
            }
            if (selected) emit(fire, "Tile Clicked", {selected->id, selected->label, selected->value, fg::Value(std::move(keys))});
        });
    }

    void setPartValue(std::span<const std::string> path, double value) {
        const auto count = values_.size();
        auto& part = ensureChartPath(values_, path);
        if (values_.size() == count && part.value == value) return;
        part.value = value;
        updateTree();
    }
    const std::vector<Slice>& parts() const { return values_; }

    void changeValues(const NamedValues& values) {
        applyNamedValues(values_, values);
        updateTree();
    }

    void replace(std::vector<Slice> values, std::vector<glw::TreeMapNode> tree) {
        const auto keys = focusKeys();
        values_ = std::move(values);
        if (usesPaletteColors()) updateTree();
        else setRoot({.children = std::move(tree)});
        restoreFocus(keys);
    }

    void removePart(const std::string& key) {
        if (std::ranges::find(values_, key, &Slice::id) == values_.end()) return;
        const auto keys = focusKeys();
        std::map<std::string, std::vector<std::string>> children;
        for (const auto& part : values_) children[part.parent].push_back(part.id);
        std::set<std::string> removed;
        const auto collect = [&](const auto& self, const std::string& id) -> void {
            removed.insert(id);
            if (const auto group = children.find(id); group != children.end())
                for (const auto& child : group->second) self(self, child);
        };
        collect(collect, key);
        std::erase_if(values_, [&](const Slice& part) { return removed.contains(part.id); });
        updateTree();
        restoreFocus(keys);
    }

    void setPartColor(const std::string& key, std::string color) {
        const auto part = std::ranges::find(values_, key, &Slice::id);
        if (part == values_.end() || part->color == color) return;
        part->color = std::move(color);
        updateTree();
    }

    bool focusOn(std::string key) {
        if (!key.empty() && std::ranges::none_of(values_, [&](const Slice& part) { return part.parent == key; })) return false;
        std::vector<std::size_t> path;
        while (!key.empty()) {
            const auto found = std::ranges::find(values_, key, &Slice::id);
            if (found == values_.end()) return false;
            const auto sibling = [&](const Slice& part) { return part.parent == found->parent; };
            path.push_back(static_cast<std::size_t>(std::count_if(values_.begin(), found, sibling)));
            key = found->parent;
        }
        std::ranges::reverse(path);
        setFocus(std::move(path));
        return true;
    }

private:
    const Slice* partAt(std::string_view parent, std::size_t index) const {
        for (const auto& part : values_) {
            if (part.parent != parent) continue;
            if (index == 0) return &part;
            --index;
        }
        return nullptr;
    }

    std::vector<std::string> focusKeys() const {
        std::vector<std::string> keys;
        for (auto index : focus()) {
            const auto* part = partAt(keys.empty() ? std::string_view{} : std::string_view(keys.back()), index);
            if (!part) break;
            keys.push_back(part->id);
        }
        return keys;
    }
    void restoreFocus(const std::vector<std::string>& keys) {
        for (const auto& key : keys | std::views::reverse)
            if (focusOn(key)) return;
        setFocus({});
    }

    void updateTree() {
        setRoot({.children = tileTree(values_, [this](std::size_t index) { return std::optional{seriesColor(index)}; })});
    }

    void onStyleChanged() override {
        TreeMap::onStyleChanged();
        refreshThemeColors();
    }

    void onRootChanged() override {
        TreeMap::onRootChanged();
        if (Widget::root()) refreshThemeColors();
    }

    void refreshThemeColors() {
        if (usesPaletteColors()) updateTree();
    }
    bool usesPaletteColors() const {
        return std::ranges::any_of(values_, [](const Slice& part) { return part.color.starts_with(themeColorPrefix); });
    }

    std::vector<Slice> values_;
};

ControlType buttonType() {
    return {.type = "Button", .events = {{"Clicked"}, {"Pressed", {}, true}, {"Released", {}, true}},
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<FormButton>(item, std::move(fire)); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            Commands<FormButton> commands{reg, id, widget, dispatch, "FormButton"};
            commands.add("Set Text", {"Text"}, +[](FormButton& button, std::string text) { button.setText(glw::LocalizedText(std::move(text))); });
            commands.add("Set Enabled", {"Enabled"}, +[](FormButton& button, bool value) { button.setEnabled(value); });
            commands.validated("Set Accent Color", {"Color"}, +[](std::string color) { return parseChartColor(color); },
                +[](FormButton& button, ChartColor color) { button.setAccent(color); });
        },
        .properties = {{"tooltip", "Tooltip", ""}, {"enabled", "Enabled", true},
                       {"appearance", "Appearance", 0, {"Theme", "Accent", "Warning", "Custom"}}, {"color", "Accent color", ""}},
        .setTitle = [](glw::Widget& widget, const std::string& text) { static_cast<FormButton&>(widget).setText(glw::LocalizedText(text)); },
        .targetType = "FormButton", .targetLabel = "Button", .target = makeTarget<TypedControlReference<FormButton>>};
}

template<class Widget>
void addValueCommands(Commands<Widget, ValueReference<Widget>>& commands, const char* get, const char* set, const char* pin) {
    using Target = ValueReference<Widget>;
    commands.methods->method(get, &Target::read);
    commands.methods->method(set, &Target::write, {pin});
}

ControlType labelType() {
    return {.type = "Label",
        .create = [](const FormItem& item, FormEvent) { return std::make_unique<FormLabel>(item); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormLabel, ValueReference<FormLabel>> commands{reg, id, widget, dispatch, "FormLabel"};
            addValueCommands(commands, "Get Text", "Set Text", "Text");
            commands.validated("Set Text Color", {"Color"}, +[](std::string color) { return parseChartColor(color); },
                +[](FormLabel& label, ChartColor color) { label.setTextColor(color); });
        },
        .properties = {{"tooltip", "Tooltip", ""}, {"color", "Text color", ""}, {"fontSize", "Font size", 0.0, {}, 0, 96},
                       {"textAlignment", "Text alignment", 0, {"Start", "Center", "End"}}, {"wrap", "Wrap text", false}},
        .setTitle = [](glw::Widget& widget, const std::string& text) { static_cast<FormLabel&>(widget).setCaption(text); },
        .targetType = "FormLabel", .targetLabel = "Label", .target = makeTarget<ValueReference<FormLabel>>};
}

ControlType lineEditType() {
    return {.type = "LineEdit", .events = {{"Text Changed", {{"Text", "string"}}}, {"Submitted", {{"Text", "string"}}}},
        .create = [](const FormItem& item, FormEvent fire) {
            return std::make_unique<FormLineEdit>(ControlSettings(item), fire);
        },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormLineEdit, ValueReference<FormLineEdit>> commands{reg, id, widget, dispatch, "FormLineEdit"};
            addValueCommands(commands, "Get Text", "Set Text", "Text");
            commands.add("Set Placeholder", {"Text"}, +[](FormLineEdit& field, std::string text) {
                field.setPlaceholder(glw::LocalizedText(std::move(text)));
            });
            commands.add("Set Enabled", {"Enabled"}, +[](FormLineEdit& field, bool enabled) { field.setEnabled(enabled); });
        },
        .properties = {{"text", "Initial text", ""}, {"placeholder", "Placeholder", ""}, {"tooltip", "Tooltip", ""},
                       {"enabled", "Enabled", true}},
        .targetType = "FormLineEdit", .targetLabel = "Line Edit", .target = makeTarget<ValueReference<FormLineEdit>>};
}

ControlType checkBoxType() {
    return {.type = "CheckBox", .events = {{"Toggled", {{"Checked", "bool"}}}},
        .create = [](const FormItem& item, FormEvent fire) {
            return std::make_unique<FormCheckBox>(item, ControlSettings(item), fire);
        },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormCheckBox, ValueReference<FormCheckBox>> commands{reg, id, widget, dispatch, "FormCheckBox"};
            addValueCommands(commands, "Is Checked", "Set Checked", "Checked");
            commands.add("Set Text", {"Text"}, +[](FormCheckBox& box, std::string text) { box.setText(glw::LocalizedText(std::move(text))); });
            commands.add("Set Enabled", {"Enabled"}, +[](FormCheckBox& box, bool enabled) { box.setEnabled(enabled); });
        },
        .properties = {{"checked", "Initially checked", false}, {"tooltip", "Tooltip", ""}, {"enabled", "Enabled", true}},
        .setTitle = [](glw::Widget& widget, const std::string& text) {
            static_cast<FormCheckBox&>(widget).setText(glw::LocalizedText(text));
        },
        .targetType = "FormCheckBox", .targetLabel = "Check Box", .target = makeTarget<ValueReference<FormCheckBox>>};
}

ControlType menuBarType() {
    return {.type = "MenuBar", .events = {{"Action Triggered", {{"Key", "string"}, {"Checked", "bool"}}}},
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<FormMenuBar>(item, fire); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormMenuBar> commands{reg, id, widget, dispatch, "FormMenuBar"};
            commands.add("Set Action Enabled", {"Key", "Enabled"}, +[](FormMenuBar& menu, std::string key, bool enabled) {
                menu.setActionEnabled(key, enabled);
            });
            commands.add("Set Action Checked", {"Key", "Checked"}, +[](FormMenuBar& menu, std::string key, bool checked) {
                menu.setActionChecked(key, checked);
            });
        },
        .properties = {{"menus", "Menus", fg::Json::parse(R"([{"text":"&File","items":[{"id":"open","text":"&Open"}]}])")}},
        .targetType = "FormMenuBar", .targetLabel = "Menu Bar", .target = makeTarget<TypedControlReference<FormMenuBar>>};
}

template<class Chart> void registerChartCommands(Commands<Chart>& commands) {
    commands.add("Set Title", {"Title"}, +[](Chart& chart, std::string title) { chart.setTitle(glw::LocalizedText(std::move(title))); });
    commands.add("Set Legend Visible", {"Visible"}, +[](Chart& chart, bool visible) { chart.setLegendVisible(visible); });
}

ControlType lineType() {
    using Data = std::pair<std::string, std::vector<glw::ChartPoint>>;
    const auto values = +[](std::vector<double> y) { return numberedPoints(y); };
    const auto setValues = +[](FormLineChart& chart, std::vector<glw::ChartPoint> points) {
        auto& line = chart.ensure(""); line.clear(); line.append(points);
    };
    return {.type = "LineChart", .events = {{"Point Clicked", {{"Series", "string"}, {"X", "float"}, {"Y", "float"}}},
                 {"View Changed", {{"X Min", "float"}, {"X Max", "float"}, {"Y Min", "float"}, {"Y Max", "float"}}, true}},
        .create = [](const FormItem& item, const FormEvent& fire) { return std::make_unique<FormLineChart>(item, fire); },
        .operations = [values, setValues](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            Commands<FormLineChart> commands{reg, id, widget, dispatch, "FormLineChart", "Charts"};
            if (id.empty()) registerChartCommands(commands);
            commands.validated("Set Values", {"Values"}, values, setValues);
            if (!id.empty()) commands.validated("SetSeries", {"Values"}, values, setValues);
            const auto convert = +[](std::string id, Points points) { return Data{std::move(id), chartPoints(points)}; };
            commands.validated("Set Points", {"Series", "Points"}, convert, +[](FormLineChart& chart, Data data) {
                auto& line = chart.ensure(data.first); line.clear(); line.append(data.second);
            });
            commands.validated("Append Points", {"Series", "Points"}, convert, +[](FormLineChart& chart, Data data) {
                chart.ensure(data.first).append(data.second);
            });
            commands.add("Clear Series", {"Series"}, +[](FormLineChart& chart, std::string id) { if (auto* line = chart.find(id)) line->clear(); });
            commands.add("Set Series Visible", {"Series", "Visible"}, +[](FormLineChart& chart, std::string id, bool visible) {
                if (auto* line = chart.find(id)) line->setVisible(visible);
            });
            commands.add("Add Series", {"Series", "Name"}, +[](FormLineChart& chart, std::string id, std::string label) {
                auto& line = chart.ensure(id);
                if (!label.empty()) line.setName(glw::LocalizedText(std::move(label)));
            });
            commands.validated("Set Series Color", {"Series", "Color"}, +[](std::string id, std::string color) {
                return std::pair{std::move(id), parseChartColor(color)};
            }, +[](FormLineChart& chart, std::pair<std::string, ChartColor> data) {
                auto& series = chart.ensure(data.first);
                if (data.second.themeIndex) series.setThemeColor(*data.second.themeIndex);
                else series.setColor(data.second.fixed);
            });
            commands.add("Remove Series", {"Series"}, +[](FormLineChart& chart, std::string id) { chart.remove(id); });
            commands.validated("Set View Range", {"X Min", "X Max"}, +[](double low, double high) {
                if (!(finite(low) < finite(high))) throw fg::ScriptError("The minimum must be below the maximum.");
                return glw::ChartRange{low, high};
            }, +[](FormLineChart& chart, glw::ChartRange range) { chart.setXView(range); });
            commands.add("Reset View", {}, +[](FormLineChart& chart) { chart.resetView(); });
            commands.read("Get Series Count", {}, +[](const FormLineChart& chart) { return std::int64_t(chart.series().size()); });
            commands.read("Get Series Keys", {}, +[](const FormLineChart& chart) { return chart.keys(); });
            commands.read("Get Point Count", {"Series"}, +[](const FormLineChart& chart, std::string key) {
                const auto* series = chart.find(key);
                return series ? std::int64_t(series->data().size()) : std::int64_t{0};
            });
            commands.read("Get Point", {"Series", "Index"}, +[](const FormLineChart& chart, std::string key, std::int64_t index) {
                const auto* series = chart.find(key);
                if (!series) throw fg::ScriptError("Line series not found: " + key);
                const auto& data = series->data();
                const auto point = chartIndex(index, data.size(), "Point index is out of range.");
                return std::make_shared<glw::ChartPoint>(data.x(point), data.y(point));
            }, "Returns a point at a zero-based index in the series.");
        },
        .properties = chartProperties({{"xAxis", "X axis", 0, {"Number", "Time"}},
            {"yMode", "Y range", 0, {"Automatic", "Manual"}}, {"yMin", "Y minimum", 0.0, {}, -1e12, 1e12},
            {"yMax", "Y maximum", 100.0, {}, -1e12, 1e12},
            {"zero", "Include zero", false, {}, 0, 100, true}, {"logY", "Logarithmic Y", false, {}, 0, 100, true},
            {"y2Mode", "Second Y range", 0, {"Automatic", "Manual"}, 0, 100, true},
            {"y2Min", "Second Y minimum", 0.0, {}, -1e12, 1e12, true}, {"y2Max", "Second Y maximum", 100.0, {}, -1e12, 1e12, true},
            {"window", "Live window", 0.0, {}, 0, 1e12, true}}),
        .setTitle = [](glw::Widget& widget, const std::string& title) { static_cast<FormLineChart&>(widget).setTitle(glw::LocalizedText(title)); },
        .targetType = "FormLineChart", .targetLabel = "Line", .target = makeTarget<TypedControlReference<FormLineChart>>};
}

ControlType barType() {
    using Values = std::pair<std::string, std::vector<double>>;
    struct Series { std::string key, name; std::optional<glw::Color> color; };
    struct Category { std::string name; double value; std::string series; };
    return {.type = "BarChart",
        .create = [](const FormItem& item, FormEvent) { return std::make_unique<FormBarChart>(item); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormBarChart> commands{reg, id, widget, dispatch, "FormBarChart", "Charts"};
            registerChartCommands(commands);
            commands.add("Set Categories", {"Categories"}, +[](FormBarChart& chart, std::vector<std::string> names) {
                chart.setLabels(std::move(names));
            });
            commands.validated("Add Category", {"Category", "Value", "Series"}, +[](std::string category, double value, std::string series) {
                if (!series.empty()) series = checkedLevelName(std::move(series));
                return Category{checkedLevelName(std::move(category)), finite(value), std::move(series)};
            }, +[](FormBarChart& chart, Category category) {
                chart.addCategoryValue(std::move(category.name), category.value, std::move(category.series));
            });
            reg.mutableFunction("FormBarChart.Add Category")->doc =
                "Appends a category with a value. Leave Series empty to use the first series or create one on an empty chart.";
            commands.validated("Add Series", {"Series", "Name", "Color"}, +[](std::string key, std::string name, std::string color) {
                return Series{checkedLevelName(std::move(key)), std::move(name), parseColor(color)};
            }, +[](FormBarChart& chart, Series series) { chart.add(series.key, std::move(series.name), series.color); });
            commands.validated("Set Series Values", {"Series", "Values"}, +[](std::string key, std::vector<double> values) {
                for (const double value : values) finite(value);
                return Values{checkedLevelName(std::move(key)), std::move(values)};
            }, +[](FormBarChart& chart, Values data) { chart.setSeriesValues(data.first, std::move(data.second)); });
            commands.add("Set Series Visible", {"Series", "Visible"}, +[](FormBarChart& chart, std::string key, bool visible) {
                if (const auto series = chart.indexOf(key)) chart.setSeriesVisible(*series, visible);
            });
            commands.read("Get Category Count", {}, +[](const FormBarChart& chart) { return std::int64_t(chart.categoryCount()); });
            commands.read("Get Category Name", {"Index"}, +[](const FormBarChart& chart, std::int64_t index) {
                return chart.category(chartIndex(index, chart.categoryCount(), "Category index is out of range.")).source;
            });
            commands.read("Get Series Count", {}, +[](const FormBarChart& chart) { return std::int64_t(chart.seriesCount()); });
            commands.read("Get Series Keys", {}, +[](const FormBarChart& chart) { return chart.keys(); });
            commands.read("Get Bar Value", {"Series", "Category Index"}, +[](const FormBarChart& chart, std::string key, std::int64_t index) {
                const auto series = chart.indexOf(key);
                if (!series) throw fg::ScriptError("Bar series not found: " + key);
                return chart.value(*series, chartIndex(index, chart.categoryCount(), "Category index is out of range."));
            }, "Returns the series value at a zero-based category index.");
        },
        .properties = chartProperties({{"barLayout", "Bar layout", 0, {"Grouped", "Stacked", "Percent"}},
            {"orientation", "Orientation", 0, {"Vertical", "Horizontal"}}, {"categories", "Categories", fg::Json::array()}}),
        .setTitle = [](glw::Widget& widget, const std::string& title) { static_cast<FormBarChart&>(widget).setTitle(glw::LocalizedText(title)); },
        .targetType = "FormBarChart", .targetLabel = "Bar Chart", .target = makeTarget<TypedControlReference<FormBarChart>>};
}

ControlType pieType() {
    using Data = std::pair<std::vector<Slice>, std::vector<glw::PieSlice>>;
    const auto replace = +[](FormPieChart& chart, Data data) { chart.replace(std::move(data.first), std::move(data.second)); };
    return {.type = "PieChart", .events = {{"Slice Clicked", {{"Key", "string"}, {"Label", "string"}, {"Value", "float"}}},
                 {"Drill Changed", {{"Key", "string"}, {"Depth", "int"}, {"Path", "array<string>"}}, true}},
        .create = [](const FormItem& item, const FormEvent& fire) { return std::make_unique<FormPieChart>(item, fire); },
        .operations = [replace](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            Commands<FormPieChart> commands{reg, id, widget, dispatch, "FormPieChart", "Charts"};
            if (id.empty()) registerChartCommands(commands);
            commands.validated("Set Slices", {"Slices"}, +[](Slices slices) {
                std::vector<Slice> values;
                values.reserve(slices.size());
                for (const auto& slice : slices) {
                    if (!slice) throw fg::ScriptError("A pie slice is missing.");
                    values.push_back(*slice);
                }
                auto tree = pieTree(values);
                return Data{std::move(values), std::move(tree)};
            }, replace);
            if (!id.empty()) commands.validated("SetSeries", {"Values"}, +[](std::vector<double> numbers) {
                std::vector<Slice> values;
                for (double value : numbers) {
                    auto label = std::to_string(values.size() + 1);
                    values.push_back({label, label, value, {}, {}});
                }
                auto tree = pieTree(values);
                return Data{std::move(values), std::move(tree)};
            }, replace);
            commands.validated("Set Slice Value", {"Key", "Value"}, +[](std::string key, double value) {
                return std::pair{checkedLevelName(std::move(key)), finite(value)};
            }, +[](FormPieChart& chart, std::pair<std::string, double> data) { chart.changeValue(data.first, data.second); });
            if (id.empty()) {
                reg.mutableFunction("FormPieChart.Set Slice Value")->userCreatable = false;
                reg.markDirty();
            }
            commands.add("Set Focus", {"Key"}, +[](FormPieChart& chart, std::string id) { chart.drillTo(std::move(id)); });
            commands.add("Go Up", {}, +[](FormPieChart& chart) { chart.zoomOut(); });
            commands.read("Get Slice Count", {}, +[](const FormPieChart& chart) { return std::int64_t(chart.parts().size()); },
                "Counts all slices, including nested slices.");
            commands.read("Get Slice Keys", {}, +[](const FormPieChart& chart) { return partKeys(chart.parts()); });
            commands.read("Get Slice Value", {"Key"}, +[](const FormPieChart& chart, std::string key) {
                return partValue(chart.parts(), key);
            });
        },
        .properties = chartProperties({{"shares", "Show percentages", true}, {"hole", "Donut hole (%)", 0.0, {}, 0, 90},
            {"totalLabel", "Total label", "", {}, 0, 100, true}, {"angle", "Start angle", -90.0, {}, -360, 360, true},
            {"rings", "Rings", 0, {}, 0, 6, true}, {"top", "Top slices", 0, {}, 0, 1000, true}}),
        .setTitle = [](glw::Widget& widget, const std::string& title) { static_cast<FormPieChart&>(widget).setTitle(glw::LocalizedText(title)); },
        .targetType = "FormPieChart", .targetLabel = "Pie", .target = makeTarget<TypedControlReference<FormPieChart>>};
}

ControlType treeMapType() {
    using Data = std::pair<std::vector<Slice>, std::vector<glw::TreeMapNode>>;
    return {.type = "TreeMap", .events = {{"Tile Clicked", {{"Key", "string"}, {"Label", "string"}, {"Value", "float"},
                                                         {"Path", "array<string>"}}}},
        .create = [](const FormItem& item, const FormEvent& fire) { return std::make_unique<FormTreeMap>(item, fire); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormTreeMap> commands{reg, id, widget, dispatch, "FormTreeMap", "Charts"};
            commands.add("Set Title", {"Title"}, +[](FormTreeMap& chart, std::string title) {
                chart.setTitle(glw::LocalizedText(std::move(title)));
            });
            commands.validated("Set Tiles", {"Tiles"}, +[](Tiles tiles) {
                std::vector<Slice> values;
                values.reserve(tiles.size());
                for (const auto& tile : tiles) {
                    if (!tile) throw fg::ScriptError("A TreeMap tile is missing.");
                    values.push_back(tile->part);
                }
                auto tree = tileTree(values, [](std::size_t) -> std::optional<glw::Color> { return {}; });
                return Data{std::move(values), std::move(tree)};
            }, +[](FormTreeMap& chart, Data data) { chart.replace(std::move(data.first), std::move(data.second)); });
            commands.add("Remove Tile", {"Key"}, +[](FormTreeMap& chart, std::string key) { chart.removePart(key); });
            commands.add("Clear Tiles", {}, +[](FormTreeMap& chart) { chart.replace({}, {}); });
            commands.validated("Set Tile Color", {"Key", "Color"}, +[](std::string key, std::string color) {
                parseChartColor(color);
                return std::pair{std::move(key), std::move(color)};
            }, +[](FormTreeMap& chart, std::pair<std::string, std::string> data) {
                chart.setPartColor(data.first, std::move(data.second));
            });
            commands.add("Set Visible Levels", {"Levels"}, +[](FormTreeMap& chart, std::int64_t levels) {
                chart.setDepth(static_cast<int>(std::clamp<std::int64_t>(levels, 1, Form::maxDepth)));
            });
            commands.add("Set Focus", {"Key"}, +[](FormTreeMap& chart, std::string key) { chart.focusOn(std::move(key)); });
            commands.add("Go Up", {}, +[](FormTreeMap& chart) { chart.zoomOut(); });
            commands.read("Get Tile Count", {}, +[](const FormTreeMap& chart) { return std::int64_t(chart.parts().size()); },
                "Counts all tiles, including nested tiles.");
            commands.read("Get Tile Keys", {}, +[](const FormTreeMap& chart) { return partKeys(chart.parts()); });
            commands.read("Get Tile Value", {"Key"}, +[](const FormTreeMap& chart, std::string key) {
                return partValue(chart.parts(), key);
            });
        },
        .properties = {{"titleLocation", "Title location", 0, {"Top", "Bottom"}},
                       {"titleAlignment", "Title alignment", 0, {"Start", "Center", "End"}},
                       {"depth", "Visible levels", 2, {}, 1, Form::maxDepth}},
        .setTitle = [](glw::Widget& widget, const std::string& title) { static_cast<FormTreeMap&>(widget).setTitle(glw::LocalizedText(title)); },
        .targetType = "FormTreeMap", .targetLabel = "TreeMap", .target = makeTarget<TypedControlReference<FormTreeMap>>};
}

fg::NodeDef chartCommand(const char* id, const char* title, const char* target, const char* doc) {
    fg::NodeDef node;
    node.id = id;
    node.title = title;
    node.category = std::string("Charts|") + target;
    node.doc = doc;
    node.pins = {fg::execIn(), fg::execOut(), fg::modifies(fg::dataIn("Target", target))};
    node.mutatesFirstInput = true;
    return node;
}

fg::NodeDef batchNode(const char* id, const char* title, const char* target, const char* inputType, const char* doc) {
    auto node = chartCommand(id, title, target, doc);
    node.customInputs = true;
    node.customInputType = inputType;
    return node;
}

template<class Chart>
void registerSetPartValue(fg::Registry& registry, const char* id, const char* title, const char* targetType, const char* doc) {
    auto node = chartCommand(id, title, targetType, doc);
    node.keywords = "value add update category nested drill";
    node.pins.push_back(fg::dataIn("Level 1", "string"));
    node.pins.push_back(fg::dataIn("Value", "float"));
    node.settings.push_back({.key = "levels", .label = "Path Levels", .kind = fg::NodeSetting::Kind::Count,
                             .def = "1", .min = 1, .max = Form::maxDepth});
    node.dynamicPins = [](const fg::Node& graphNode, const fg::NodeBuildCtx&, std::vector<fg::PinDef>& pins) {
        const auto text = graphNode.prop("levels", "1");
        int levels = 1;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), levels);
        if (error != std::errc{} || end != text.data() + text.size()) return;
        levels = std::clamp(levels, 1, Form::maxDepth);
        for (int level = 2; level <= levels; ++level)
            pins.insert(pins.end() - 1, fg::dataIn("Level " + std::to_string(level), "string"));
    };
    node.run = [](fg::NodeCtx& context) {
        const auto target = context.registry().unwrap<TypedControlReference<Chart>>(context.in(0));
        if (!target) throw fg::ScriptError("Connect a compatible chart to Target.");
        const auto valueIndex = context.node().dataIn.size() - 1;
        std::vector<std::string> path;
        path.reserve(valueIndex - 1);
        for (std::size_t i = 1; i < valueIndex; ++i) path.push_back(checkedLevelName(context.inString(i)));
        const double value = finite(context.inFloat(valueIndex));
        target->template update<Chart>([path = std::move(path), value](Chart& chart) { chart.setPartValue(path, value); });
    };
    registry.addNode(std::move(node));
}

template<class Chart>
void registerNamedValues(fg::Registry& registry, const char* id, const char* title, const char* targetType, const char* doc) {
    auto node = batchNode(id, title, targetType, "float", doc);
    node.run = [](fg::NodeCtx& context) {
        const auto target = context.registry().unwrap<TypedControlReference<Chart>>(context.in(0));
        if (!target) throw fg::ScriptError("Connect a compatible chart to Target.");
        const auto& compiled = context.node();
        NamedValues values;
        for (std::size_t i = 1; i < compiled.dataIn.size(); ++i) {
            auto key = checkedLevelName(compiled.pins[compiled.dataIn[i]].name);
            const auto& value = context.in(i);
            if (!value.isNumber()) throw fg::ScriptError("Chart item '" + key + "' needs a number.");
            values.emplace_back(std::move(key), finite(value.toFloat()));
        }
        if (values.empty()) return;
        target->template update<Chart>([values = std::move(values)](Chart& chart) { chart.changeValues(values); });
    };
    registry.addNode(std::move(node));
}

void registerChartBatches(fg::Registry& registry) {
    auto series = batchNode("form.chart.set-named-series", "Set Named Series", "FormLineChart", "array<float>",
        "Add an input for each series in Details. Use the series key as the pin name. Supply an array of Y values or ChartPoint values.");
    series.run = [](fg::NodeCtx& context) {
        const auto target = context.registry().unwrap<TypedControlReference<FormLineChart>>(context.in(0));
        if (!target) throw fg::ScriptError("Connect a line chart to Target.");
        const auto& node = context.node();
        std::vector<std::pair<std::string, std::vector<glw::ChartPoint>>> updates;
        for (std::size_t i = 1; i < node.dataIn.size(); ++i) {
            const auto& name = node.pins[node.dataIn[i]].name;
            const auto data = context.in(i).array();
            if (!data) throw fg::ScriptError("Series '" + name + "' needs an array of numbers or points.");
            std::vector<glw::ChartPoint> points;
            points.reserve(data->items.size());
            for (const auto& value : data->items) {
                if (value.isNumber()) points.push_back({double(points.size()), finite(value.toFloat())});
                else if (const auto point = context.registry().unwrap<glw::ChartPoint>(value))
                    points.push_back({finite(point->x), finite(point->y)});
                else throw fg::ScriptError("Invalid point in series '" + name + "'.");
            }
            updates.emplace_back(name, std::move(points));
        }
        if (updates.empty()) return;
        target->update<FormLineChart>([updates = std::move(updates)](FormLineChart& chart) {
            for (const auto& [name, points] : updates) {
                auto& line = chart.ensure(name);
                line.clear();
                line.append(points);
            }
        });
    };
    registry.addNode(std::move(series));

    registerNamedValues<FormPieChart>(registry, "form.chart.set-named-slices", "Set Named Slices", "FormPieChart",
        "Add an input for each slice in Details. The pin name is the slice key. Existing labels, colors and parents are kept.");
    registerNamedValues<FormTreeMap>(registry, "form.chart.set-named-tiles", "Set Named Tiles", "FormTreeMap",
        "Add a float input for each tile in Details and name it with the tile key. New keys become root tiles. Existing labels, colors and parents are kept.");
}

}

const ControlCatalog& standardControls() {
    static const ControlCatalog types{buttonType(), labelType(), lineEditType(), checkBoxType(), menuBarType(),
                                      lineType(), barType(), pieType(), treeMapType()};
    return types;
}

glw::Icon resourceIcon(const fg::Json& resource) {
    const auto svg = resource["svg"].asString();
    if (svg.empty()) return {};
    try { return glw::Icon::fromSvg(svg); }
    catch (const std::exception&) { return {}; }
}

bool validColor(std::string_view text, bool chartColor) {
    try {
        if (chartColor) parseChartColor(text);
        else parseColor(text);
        return true;
    } catch (const fg::ScriptError&) {
        return false;
    }
}

void ControlType::bind(fg::Registry& reg, const FormItem& item, glw::Widget* widget, const UiDispatch& dispatch) const {
    BindingSource scope(reg);
    for (const auto& event : events) reg.addTransientEvent(item.id + "." + event.name, event.parameters);
    bindLegacyVisibility(reg, item.id, widget, dispatch);
    if (operations) operations(reg, item.id, widget, dispatch);
}

void bindItem(fg::Registry& reg, const FormItem& item, glw::Widget* widget, const UiDispatch& dispatch, FormBindings* bindings) {
    const auto* type = item.control() ? &findControl(standardControls(), item.control()->type) : nullptr;
    BindingSource scope(reg);
    if (type) type->bind(reg, item, widget, dispatch);
    else bindLegacyVisibility(reg, item.id, widget, dispatch);

    reg.addHostVariable(item.id, item.displayTitle().empty() ? item.id : item.displayTitle(),
        item.dock ? "FormDockWidget" : type && type->targetType ? type->targetType : "FormControl",
        [id = item.id](fg::Instance& instance) -> fg::Value {
            const auto* bindings = static_cast<const FormBindings*>(instance.userData());
            if (bindings) {
                const auto found = bindings->controls.find(id);
                if (found != bindings->controls.end()) return found->second;
            }
            throw fg::ScriptError("Form control is unavailable: " + id);
        }, item.dock ? "Dock Widget" : type && type->targetLabel ? type->targetLabel : "Layout");
    if (widget && bindings) {
        if (item.dock) bindings->controls.emplace(item.id, makeTarget<TypedControlReference<FormDockContent>>(reg, item, *widget, dispatch));
        else bindings->controls.emplace(item.id, type && type->target ? type->target(reg, item, *widget, dispatch)
                                                             : makeTarget<ControlReference>(reg, item, *widget, dispatch));
    }
}

void registerFormNodes(fg::Registry& reg) {
    reg.addEvent("Form.Opened");
    reg.addEvent(formHeartbeatEvent);
    reg.registerClass<glw::ChartPoint>("ChartPoint", "Charts").property("X", &glw::ChartPoint::x).property("Y", &glw::ChartPoint::y);
    reg.registerClass<Slice>("PieSlice", "Charts").property("Key", &Slice::id).property("Label", &Slice::label)
        .property("Value", &Slice::value).property("Color", &Slice::color).property("Parent", &Slice::parent);
    reg.registerClass<Tile>("TreeMapTile", "Charts");
    reg.registerClass<ControlReference>("FormControl", "UI")
        .toString([](const ControlReference& target) { return target.label(); })
        .method("Set Visible", [](ControlReference& target, bool visible) {
            target.update<glw::Widget>([visible](glw::Widget& widget) {
                if (auto* dock = dynamic_cast<FormDockContent*>(&widget)) dock->setPanelVisible(visible);
                else widget.setVisible(visible);
            });
        }, {"Visible"})
        .method("Set Tooltip", [](ControlReference& target, std::string text) {
            target.update<glw::Widget>([text = std::move(text)](glw::Widget& widget) { widget.setToolTip(glw::LocalizedText(text)); });
        }, {"Text"});
    auto dock = reg.registerClass<TypedControlReference<FormDockContent>>("FormDockWidget", "UI");
    dock.base<ControlReference>().toString([](const TypedControlReference<FormDockContent>& target) { return target.label(); });
    dock.method("Set Title", [](TypedControlReference<FormDockContent>& target, std::string title) {
        target.update<FormDockContent>([title = std::move(title)](FormDockContent& view) {
            view.setPanelTitle(glw::LocalizedText(title));
        });
    }, {"Title"});
    dock.method("Activate", [](TypedControlReference<FormDockContent>& target) {
        target.update<FormDockContent>([](FormDockContent& view) { view.activate(); });
    });
    for (const auto& control : standardControls())
        control.operations(reg, {}, nullptr, {});
    registerSetPartValue<FormPieChart>(reg, "m:FormPieChart.Set Slice", "Set Slice Value", "FormPieChart",
        "Adds or updates a pie slice. In Details, increase Path Levels to add a name pin for each nested level.");
    registerSetPartValue<FormTreeMap>(reg, "m:FormTreeMap.Set Tile Value", "Set Tile Value", "FormTreeMap",
        "Adds or updates a TreeMap tile. In Details, increase Path Levels to add a name pin for each nested level.");
    registerChartBatches(reg);
    registerPaletteColor(reg, false);
    registerPaletteColor(reg, true);
    reg.addFunction("Charts.Make Point", [](double x, double y) { return std::make_shared<glw::ChartPoint>(finite(x), finite(y)); },
                    {"X", "Y"}).makePure().withResultName("Point");
    reg.addFunction("Charts.Points From Columns", [](std::vector<double> x, std::vector<double> y) {
        if (x.size() != y.size()) throw fg::ScriptError("X and Y must have the same number of values.");
        std::vector<std::shared_ptr<glw::ChartPoint>> points;
        points.reserve(x.size());
        for (std::size_t i = 0; i < x.size(); ++i) points.push_back(std::make_shared<glw::ChartPoint>(finite(x[i]), finite(y[i])));
        return points;
    }, {"X", "Y"}).makePure().withResultName("Points");
    reg.addFunction("Charts.Make Slice", [](std::string key, std::string label, double value, std::string color, std::string parent) {
        parseChartColor(color);
        return std::make_shared<Slice>(std::move(key), std::move(label), finite(value), std::move(color), std::move(parent));
    }, {"Key", "Label", "Value", "Color", "Parent"}).makePure().withResultName("Slice");
    reg.addFunction("Charts.Make Tile", [](std::string key, std::string label, double value, std::string color, std::string parent) {
        parseChartColor(color);
        if (label.empty()) label = key;
        return std::make_shared<Tile>(Tile{{checkedLevelName(std::move(key)), std::move(label), finite(value),
                                            std::move(color), std::move(parent)}});
    }, {"Key", "Label", "Value", "Color", "Parent"}).makePure().withResultName("Tile");
    reg.addFunction("Charts.Tiles From Columns", [](std::vector<std::string> keys, std::vector<double> values,
                                                  std::vector<std::string> labels, std::vector<std::string> parents) {
        const auto count = keys.size();
        if (values.size() != count || (!labels.empty() && labels.size() != count) || (!parents.empty() && parents.size() != count))
            throw fg::ScriptError("Supply one key and value per tile. Labels and parents can be empty or have the same length.");
        std::vector<std::shared_ptr<Tile>> tiles;
        tiles.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            auto label = labels.empty() || labels[i].empty() ? keys[i] : std::move(labels[i]);
            tiles.push_back(std::make_shared<Tile>(Tile{{checkedLevelName(std::move(keys[i])), std::move(label), finite(values[i]),
                                                        {}, parents.empty() ? std::string{} : std::move(parents[i])}}));
        }
        return tiles;
    }, {"Keys", "Values", "Labels", "Parents"}).makePure().withResultName("Tiles");
    reg.addFunction("Charts.Slices From Columns", [](std::vector<std::string> keys, std::vector<std::string> labels, std::vector<double> values) {
        if (keys.size() != values.size() || (!labels.empty() && labels.size() != values.size()))
            throw fg::ScriptError("Supply a key for each value and either all labels or none.");
        std::vector<std::shared_ptr<Slice>> slices;
        slices.reserve(values.size());
        for (std::size_t i = 0; i < values.size(); ++i) {
            auto label = labels.empty() ? keys[i] : std::move(labels[i]);
            slices.push_back(std::make_shared<Slice>(std::move(keys[i]), std::move(label), finite(values[i]), std::string{}, std::string{}));
        }
        return slices;
    }, {"Keys", "Labels", "Values"}).makePure().withResultName("Slices");
}

}
