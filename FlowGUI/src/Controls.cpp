// SPDX-License-Identifier: GPL-3.0-only
#include "ControlSupport.hpp"
#include "EmbeddedEvents.hpp"
#include "FormLayoutView.hpp"

#include <FlowGraph/StandardApp.hpp>
#include <FlowGraph/SharedTypes/Geometry.hpp>
#include <GLWidgets/Charts/BarChart.hpp>
#include <GLWidgets/Charts/LineChart.hpp>
#include <GLWidgets/Charts/PieChart.hpp>
#include <GLWidgets/Charts/TreeMap.hpp>
#include <GLWidgets/Widgets/Button.hpp>
#include <GLWidgets/Widgets/CheckBox.hpp>
#include <GLWidgets/Widgets/CollapsiblePanel.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/LineEdit.hpp>
#include <GLWidgets/Widgets/SearchField.hpp>
#include <GLWidgets/Widgets/MenuBar.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <iterator>
#include <map>
#include <mutex>
#include <random>
#include <ranges>
#include <set>
#include <span>

namespace flowgui {
using namespace controls;
namespace {

using Points = std::vector<std::shared_ptr<const fg::Point2D>>;

using ColorInput = std::shared_ptr<const fg::Color>;
std::string colorText(const ColorInput& color) { return color ? color->text() : std::string{}; }

struct ChartItem {
    std::string id, label;
    double value = 0;
    std::string color, parent;
};
using ChartItems = std::vector<std::shared_ptr<ChartItem>>;

class BindingSource {
public:
    explicit BindingSource(fg::Registry& reg) : reg_(reg), old_(reg.source()) { reg_.beginSource(controlBindingSource); }
    ~BindingSource() { reg_.beginSource(old_); }
private:
    fg::Registry& reg_;
    std::string old_;
};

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

const FormBindings::ChartPalette& defaultChartPalette() {
    static const auto palette = glw::Theme::dark().chart.series;
    return palette;
}

std::optional<glw::Color> resolveColor(const ChartColor& color, const glw::UiContext* ui) {
    if (!color.themeIndex) return color.fixed;
    const auto& palette = ui ? ui->theme.chart.series : defaultChartPalette();
    return palette[*color.themeIndex % palette.size()];
}

// A 0.7 Color input is a string, including in graphs that generate it at
// runtime. Keep the old conversion local to these commands.
template<class CommandsType, class Text, class Typed, class Apply>
void colorCommand(CommandsType& commands, const std::string& title, std::vector<std::string> pins,
                  Text fromText, Typed fromColor, Apply apply) {
    commands.validated(title.c_str(), pins, fromText, apply);
    if (!commands.methods) return;
    const auto prefix = commands.methods->type()->name + ".";
    const auto current = title + " (Color)";
    commands.validated(current.c_str(), std::move(pins), fromColor, apply);
    commands.registry.mutableFunction(prefix + current)->withTitle(title);
    commands.registry.mutableFunction(prefix + title)->deprecation =
        {"0.8.0", "Use " + title + " with a Color input."};
}

auto partColor(std::string key, std::string color) {
    parseChartColor(color);
    return std::pair{std::move(key), std::move(color)};
}

void registerPaletteColor(fg::Registry& registry, bool random, bool asText) {
    const std::string title = random ? "Random Theme Color" : "Theme Color";
    fg::NodeDef node;
    node.id = "fn:Charts." + title + (asText ? "" : " (Color)");
    if (asText) node.deprecation = {"0.8.0", "Use " + title + " with a Color output."};
    node.title = title;
    node.category = "Charts|Colors";
    node.pure = true;
    node.style = fg::NodeStyle::Pure;
    node.doc = random ? "Chooses a color from the active theme palette and returns its RGB value as #RRGGBB."
                      : "Returns the RGB value (#RRGGBB) at a zero-based index in the active theme palette. The index wraps.";
    if (!random) node.pins.push_back(fg::dataIn("Index", "int"));
    node.pins.push_back(fg::dataOut("Color", asText ? "string" : "Color"));
    node.run = [random, asText](fg::NodeCtx& context) {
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
        auto text = rgbText(colors[index]);
        if (asText) context.out(0, std::move(text));
        else context.out(0, context.registry().wrap(std::make_shared<fg::Color>(fg::Color::parse(text))));
    };
    registry.addNode(std::move(node));
}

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

double chartNumber(const fg::Value& value) {
    if (!value.isNumber()) throw fg::ScriptError("Chart data must be an array of numbers.");
    return finite(value.toFloat());
}

std::vector<double> numericValues(const std::vector<fg::Value>& values) {
    std::vector<double> numbers;
    numbers.reserve(values.size());
    for (const auto& value : values) numbers.push_back(chartNumber(value));
    return numbers;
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
std::vector<Part> buildChartTree(const std::vector<ChartItem>& slices, Make make) {
    std::set<std::string> ids;
    std::map<std::string, std::vector<const ChartItem*>> groups;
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

std::vector<glw::PieSlice> pieTree(const std::vector<ChartItem>& slices) {
    return buildChartTree<glw::PieSlice>(slices, [](const ChartItem& slice, std::vector<glw::PieSlice> children) {
        const auto color = parseChartColor(slice.color);
        return glw::PieSlice{.label = glw::LocalizedText(slice.label), .value = finite(slice.value),
                             .color = color.fixed, .children = std::move(children), .id = slice.id,
                             .themeColorIndex = color.themeIndex};
    });
}

template<class PaletteColor>
std::vector<glw::TreeMapNode> tileTree(const std::vector<ChartItem>& parts, PaletteColor paletteColor) {
    return buildChartTree<glw::TreeMapNode>(parts, [paletteColor](const ChartItem& part, std::vector<glw::TreeMapNode> children) {
        const auto color = parseChartColor(part.color);
        return glw::TreeMapNode{.label = glw::LocalizedText(part.label), .value = finite(part.value),
                                .color = color.themeIndex ? paletteColor(*color.themeIndex) : color.fixed,
                                .children = std::move(children)};
    });
}

using NamedValues = std::vector<std::pair<std::string, double>>;

bool applyNamedValues(std::vector<ChartItem>& parts, const NamedValues& values) {
    bool changed = false;
    for (const auto& [key, value] : values) {
        const auto found = std::ranges::find(parts, key, &ChartItem::id);
        if (found == parts.end()) parts.push_back({key, key, value, {}, {}});
        else if (found->value != value) found->value = value;
        else continue;
        changed = true;
    }
    return changed;
}

std::vector<ChartItem> chartParts(const fg::Json& rows) {
    std::vector<ChartItem> parts;
    for (const auto& row : rows.items())
        parts.push_back({row["id"].asString(), row["label"].asString(row["id"].asString()), row["value"].asFloat(1),
                         row["color"].asString(), row["parent"].asString()});
    return parts;
}

std::shared_ptr<ChartItem> makeChartItem(std::string key, std::string label, double value, std::string color, std::string parent) {
    parseChartColor(color);
    if (label.empty()) label = key;
    return std::make_shared<ChartItem>(checkedLevelName(std::move(key)), std::move(label), finite(value),
                                       std::move(color), std::move(parent));
}

ChartItems chartItemsFromColumns(std::vector<std::string> keys, std::vector<fg::Value> values,
                                 std::vector<std::string> labels, std::vector<std::string> parents) {
    const auto count = keys.size();
    if (values.size() != count || (!labels.empty() && labels.size() != count) || (!parents.empty() && parents.size() != count))
        throw fg::ScriptError("Supply one key and value per item. Labels and parents can be empty or have the same length.");
    ChartItems result;
    result.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
        result.push_back(makeChartItem(std::move(keys[i]), labels.empty() ? std::string{} : std::move(labels[i]),
                                       chartNumber(values[i]), {}, parents.empty() ? std::string{} : std::move(parents[i])));
    return result;
}

// Script objects are mutable. Copy at the UI boundary so changes cannot leak into a live chart.
ChartItems chartSnapshot(const std::vector<ChartItem>& values) {
    ChartItems items;
    items.reserve(values.size());
    for (const auto& value : values) items.push_back(std::make_shared<ChartItem>(value));
    return items;
}

std::vector<ChartItem> unpackChartItems(const ChartItems& items) {
    std::vector<ChartItem> values;
    values.reserve(items.size());
    for (const auto& item : items) {
        if (!item) throw fg::ScriptError("A chart item is missing.");
        values.push_back(*item);
    }
    return values;
}

const ChartItem* chartPartAt(const std::vector<ChartItem>& parts, std::string_view parent, std::size_t index) {
    for (const auto& part : parts) {
        if (part.parent != parent) continue;
        if (index == 0) return &part;
        --index;
    }
    return nullptr;
}

std::vector<std::string> chartFocusKeys(const std::vector<ChartItem>& parts, std::span<const std::size_t> path) {
    std::vector<std::string> keys;
    keys.reserve(path.size());
    for (const auto index : path) {
        const auto* part = chartPartAt(parts, keys.empty() ? std::string_view{} : std::string_view(keys.back()), index);
        if (!part) break;
        keys.push_back(part->id);
    }
    return keys;
}

std::optional<std::vector<std::size_t>> chartPartPath(const std::vector<ChartItem>& parts, std::string_view key) {
    std::vector<std::size_t> path;
    while (!key.empty()) {
        const auto found = std::ranges::find(parts, key, &ChartItem::id);
        if (found == parts.end()) return {};
        const auto sibling = [&](const ChartItem& part) { return part.parent == found->parent; };
        path.push_back(static_cast<std::size_t>(std::count_if(parts.begin(), found, sibling)));
        key = found->parent;
    }
    std::ranges::reverse(path);
    return path;
}

bool removeChartBranch(std::vector<ChartItem>& parts, const std::string& key) {
    if (std::ranges::find(parts, key, &ChartItem::id) == parts.end()) return false;
    std::map<std::string_view, std::vector<std::string_view>> children;
    for (const auto& part : parts) children[part.parent].push_back(part.id);
    std::set<std::string> removed;
    const auto collect = [&](const auto& self, std::string_view id) -> void {
        removed.emplace(id);
        if (const auto group = children.find(id); group != children.end())
            for (const auto child : group->second) self(self, child);
    };
    collect(collect, key);
    std::erase_if(parts, [&](const ChartItem& part) { return removed.contains(part.id); });
    return true;
}

bool setChartPartColor(std::vector<ChartItem>& parts, std::string_view key, std::string color) {
    const auto part = std::ranges::find(parts, key, &ChartItem::id);
    if (part == parts.end() || part->color == color) return false;
    part->color = std::move(color);
    return true;
}

ChartItem& ensureChartPath(std::vector<ChartItem>& parts, std::span<const std::string> path) {
    std::string parent;
    ChartItem* part = nullptr;
    for (const auto& name : path) {
        const auto matches = [&](auto member) {
            return std::ranges::find_if(parts, [&](const ChartItem& slice) { return slice.parent == parent && slice.*member == name; });
        };
        auto found = matches(&ChartItem::id);
        if (found == parts.end()) found = matches(&ChartItem::label);
        if (found == parts.end()) {
            std::string id = name;
            for (int suffix = 2; std::ranges::find(parts, id, &ChartItem::id) != parts.end(); ++suffix)
                id = name + "#" + std::to_string(suffix);
            parts.push_back({std::move(id), name, 0, {}, parent});
            found = std::prev(parts.end());
        }
        part = &*found;
        parent = part->id;
    }
    return *part;
}

bool applyPartValues(std::vector<ChartItem>& parts, const PartUpdate::Values& changes) {
    const auto count = parts.size();
    bool changed = false;
    // First appearance determines insertion order. A label and a key can
    // resolve to the same part, in which case the last assignment wins.
    std::map<std::size_t, std::size_t> latest;
    for (const auto& [path, value, sequence] : changes) {
        auto& part = ensureChartPath(parts, path);
        auto& applied = latest[static_cast<std::size_t>(&part - parts.data())];
        if (sequence < applied) continue;
        applied = sequence;
        changed |= part.value != value;
        part.value = value;
    }
    return changed || parts.size() != count;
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
    bool write(Value value) {
        std::lock_guard lock(mutex_);
        if (value_ == value) return false;
        value_ = std::move(value);
        return true;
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

template<class Field>
class FormTextField final : public ValueWidget<Field, std::string> {
    using Base = ValueWidget<Field, std::string>;
public:
    FormTextField(const ControlSettings& settings, const FormEvent& fire)
        : Base({.text = settings["text"].asString(), .placeholder = glw::LocalizedText(settings["placeholder"].asString())},
                      settings["text"].asString()) {
        auto& edit = [&]() -> glw::LineEdit& {
            if constexpr (std::is_same_v<Field, glw::LineEdit>) return *this;
            else return this->field();
        }();
        edit.setEchoMode(static_cast<glw::LineEdit::EchoMode>(std::clamp<std::int64_t>(settings["echoMode"].asInt(), 0, 2)));
        this->valueState()->write(this->text());
        this->setToolTip(glw::LocalizedText(settings["tooltip"].asString()));
        this->setEnabled(settings["enabled"].asBool());
        this->setOnChanged([this, fire](const std::string& text) {
            this->valueState()->write(text);
            emit(fire, "Text Changed", {text});
        });
        if (fire) this->setOnSubmit([fire](const std::string& text) { emit(fire, "Submitted", {text}); });
    }
    static std::string normalizeValue(std::string value) {
        std::erase(value, '\r');
        std::ranges::replace(value, '\n', ' ');
        return value;
    }
    void applyValue() {
        auto value = this->valueState()->read();
        if (value != this->text()) this->setText(std::move(value));
    }
};

using FormLineEdit = FormTextField<glw::LineEdit>;
using FormSearch = FormTextField<glw::SearchField>;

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
        if (value_->write(Widget::normalizeValue(std::move(value)))) refreshValue<Widget>();
    }
private:
    std::shared_ptr<ControlValue<Value>> value_;
};

std::size_t chartIndex(std::int64_t index, std::size_t count, const char* message) {
    if (index < 0 || static_cast<std::uint64_t>(index) >= count) throw fg::ScriptError(message);
    return static_cast<std::size_t>(index);
}

double partValue(const std::vector<ChartItem>& parts, const std::string& id) {
    const auto item = std::ranges::find(parts, id, &ChartItem::id);
    if (item == parts.end()) throw fg::ScriptError("Chart item not found: " + id);
    return item->value;
}

std::vector<std::string> partKeys(const std::vector<ChartItem>& parts) {
    std::vector<std::string> keys;
    keys.reserve(parts.size());
    for (const auto& part : parts) keys.push_back(part.id);
    return keys;
}

void bindLegacyVisibility(fg::Registry& registry, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
    registry.addFunction(id + ".Set Visible", [id, widget, dispatch](bool visible) {
        legacyUpdate(id, widget, dispatch, [visible](glw::Widget& view) { view.setVisible(visible); });
    }, {"Visible"}).userCreatable = false;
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
                if (found != ids_.end()) emit(fire, "Point Clicked", {found->id, fg::pointText({point.x, point.y})});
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
        const auto key = id.empty() ? std::string("default") : id;
        return add(key, {.name = glw::LocalizedText(key), .markers = true});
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
    FormBarChart(const FormItem& item, FormEvent fire)
        : FormBarChart(item, std::move(fire), ControlSettings(item)) {}

    void setLabels(std::vector<std::string> names) {
        std::vector<glw::LocalizedText> labels;
        const auto retained = retainedCount(names.size());
        labels.reserve(retained);
        for (auto& name : std::span(names).last(retained)) labels.emplace_back(std::move(name));
        setCategories(std::move(labels));
    }

    void add(const std::string& key, std::string name, std::optional<glw::Color> color) {
        if (indexOf(key)) return;
        addSeries(glw::LocalizedText(name.empty() ? key : std::move(name)), color);
        keys_.push_back(key);
    }

    void setSeriesValues(const std::string& key, std::vector<double> values) {
        const auto series = seriesKey(key);
        add(series, {}, {});
        for (auto i = categoryCount(); i < values.size(); ++i)
            appendCategory(glw::LocalizedText(std::to_string(i + 1)));
        if (values.size() < categoryCount()) values.resize(categoryCount());
        setValues(*indexOf(series), std::span(values).last(categoryCount()));
    }

    void addCategoryValue(std::string category, double value, std::string series) {
        series = seriesKey(series);
        add(series, {}, {});
        std::vector<double> values(*indexOf(series) + 1);
        values.back() = value;
        appendCategory(glw::LocalizedText(std::move(category)), values);
    }

    void setBarValue(std::string series, std::int64_t category, double value) {
        const auto index = chartIndex(category, categoryCount(), "Category index is out of range.");
        finite(value);
        if (!series.empty()) checkedLevelName(series);
        series = seriesKey(series);
        add(series, {}, {});
        setValue(*indexOf(series), index, value);
    }

    std::optional<std::size_t> indexOf(std::string_view key) const {
        if (key.empty()) return keys_.empty() ? std::nullopt : std::optional<std::size_t>{0};
        const auto found = std::ranges::find(keys_, key);
        if (found == keys_.end()) return {};
        return static_cast<std::size_t>(found - keys_.begin());
    }

    const std::vector<std::string>& keys() const { return keys_; }
    std::vector<std::string> categoryNames() const {
        std::vector<std::string> names;
        names.reserve(categoryCount());
        for (std::size_t i = 0; i < categoryCount(); ++i) names.push_back(category(i).source);
        return names;
    }

private:
    FormBarChart(const FormItem& item, FormEvent fire, const ControlSettings& settings)
        : FormBarChart(std::move(fire), settings, {
              .title = glw::LocalizedText(item.title),
              .capacity = static_cast<std::size_t>(std::max<std::int64_t>(0, settings["historyCapacity"].asInt())),
              .window = static_cast<std::size_t>(std::max<std::int64_t>(0, settings["visibleCategories"].asInt()))}) {}

    FormBarChart(FormEvent fire, const ControlSettings& settings, glw::BarChart::Props props)
        : glw::BarChart(props), historyCapacity_(props.capacity), fire_(std::move(fire)) {
        configureChart(*this, settings);
        constexpr glw::BarLayout layouts[]{glw::BarLayout::Grouped, glw::BarLayout::Stacked, glw::BarLayout::Percent};
        setLayout(layouts[std::clamp<std::int64_t>(settings["barLayout"].asInt(), 0, 2)]);
        setOrientation(settings["orientation"].asInt() == 1 ? glw::Orientation::Horizontal : glw::Orientation::Vertical);

        std::vector<std::string> categories;
        for (const auto& category : settings["categories"].items()) categories.push_back(category.asString());
        std::vector<std::vector<double>> seriesValues;
        auto count = categories.size();
        for (const auto& row : settings["series"].items()) {
            const auto key = row["id"].asString();
            if (key.empty() || indexOf(key)) continue;
            add(key, row["label"].asString(key), parseColor(row["color"].asString()));
            auto& values = seriesValues.emplace_back();
            for (const auto& value : row["values"].items()) values.push_back(finite(value.asFloat()));
            count = std::max(count, values.size());
        }
        while (categories.size() < count) categories.push_back(std::to_string(categories.size() + 1));
        setLabels(std::move(categories));
        const auto skipped = count - categoryCount();
        for (std::size_t i = 0; i < seriesValues.size(); ++i) {
            const auto& values = seriesValues[i];
            setValues(i, std::span(values).subspan(std::min(skipped, values.size())));
        }
    }

    std::size_t retainedCount(std::size_t count) const {
        return historyCapacity_ == 0 ? count : std::min(historyCapacity_, count);
    }

    void onMouse(glw::MouseEvent& event) override {
        BarChart::onMouse(event);
        if (!fire_) return;
        using glw::MouseEventType;
        if (event.type == MouseEventType::Press && event.button == glw::platform::MouseButton::Left) {
            pressed_ = event.clicks == 1 ? barAt(event.position) : std::nullopt;
            pressPoint_ = event.position;
        } else if (pressed_ && event.type == MouseEventType::Move) {
            if (std::hypot(event.position.x - pressPoint_.x, event.position.y - pressPoint_.y) > 4) pressed_.reset();
        } else if (pressed_ && event.type == MouseEventType::Release && event.button == glw::platform::MouseButton::Left) {
            const auto pressed = std::exchange(pressed_, std::nullopt);
            if (pressed == barAt(event.position)) {
                const auto [series, categoryIndex] = *pressed;
                if (series < keys_.size() && categoryIndex < categoryCount())
                    emit(fire_, "Bar Clicked", {keys_[series], static_cast<std::int64_t>(categoryIndex),
                                                category(categoryIndex).source, value(series, categoryIndex)});
            }
        }
    }

    std::string seriesKey(const std::string& key) const {
        if (!key.empty()) return key;
        return keys_.empty() ? "Values" : keys_.front();
    }
    std::vector<std::string> keys_;
    const std::size_t historyCapacity_;
    FormEvent fire_;
    std::optional<std::pair<std::size_t, std::size_t>> pressed_;
    glw::Point pressPoint_{};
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
                if (const auto* leaf = at(path)) {
                    auto keys = std::make_shared<fg::ArrayData>();
                    for (auto& key : chartFocusKeys(values_, path)) keys->items.emplace_back(std::move(key));
                    emit(fire, "Slice Clicked", {leaf->id, leaf->label.source, leaf->value, fg::Value(std::move(keys))});
                }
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
    void replace(std::vector<ChartItem> values, std::vector<glw::PieSlice> tree) {
        values_ = std::move(values);
        setSlices(std::move(tree));
    }
    void changeValue(const std::string& id, double value) {
        const auto found = std::ranges::find(values_, id, &ChartItem::id);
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
    void setPartValues(const PartUpdate::Values& changes) {
        if (applyPartValues(values_, changes)) setSlices(pieTree(values_));
    }
    void changeValues(const NamedValues& values) {
        auto next = values_;
        if (!applyNamedValues(next, values)) return;
        auto tree = pieTree(next);
        replace(std::move(next), std::move(tree));
    }
    void drillTo(std::string id) {
        if (auto path = chartPartPath(values_, id)) setFocus(std::move(*path));
    }
    void removePart(const std::string& key) {
        if (removeChartBranch(values_, key)) setSlices(pieTree(values_));
    }
    void setPartColor(std::string_view key, std::string color) {
        if (setChartPartColor(values_, key, std::move(color))) setSlices(pieTree(values_));
    }
    double partTotal(std::string_view key) const {
        if (!key.empty()) {
            if (const auto path = chartPartPath(values_, key))
                if (const auto* part = at(*path)) return part->total();
            throw fg::ScriptError("Pie slice not found: " + std::string(key));
        }
        double total = 0;
        for (std::size_t i = 0; i < sliceCount(); ++i) total += slice(i).total();
        return total;
    }
    std::vector<std::string> focusKeys() const { return chartFocusKeys(values_, focus()); }
    const std::vector<ChartItem>& parts() const { return values_; }
private:
    static Props chartProps(const FormItem& item) {
        const ControlSettings p(item);
        return {.title = glw::LocalizedText(item.title), .hole = float(std::clamp(p["hole"].asFloat(), 0.0, 90.0) / 100),
                .startAngle = float(p["angle"].asFloat()), .shares = p["shares"].asBool(),
                .totalLabel = glw::LocalizedText(p["totalLabel"].asString()),
                .rings = int(std::clamp<std::int64_t>(p["rings"].asInt(), 0, 6)),
                .top = std::size_t(std::clamp<std::int64_t>(p["top"].asInt(), 0, 1000)), .others = glw::tr("Others")};
    }
    const glw::PieSlice* at(std::span<const std::size_t> path) const {
        const glw::PieSlice* part = nullptr;
        for (const auto i : path) {
            if (i >= (part ? part->children.size() : sliceCount())) return nullptr;
            part = part ? &part->children[i] : &slice(i);
        }
        return part;
    }
    std::vector<ChartItem> values_;
};

class FormTreeMap final : public glw::TreeMap {
public:
    FormTreeMap(const FormItem& item, const FormEvent& fire) : TreeMap(Props{.others = glw::tr("Others")}), fire_(fire) {
        const ControlSettings props(item);
        configureChart(*this, props);
        setTitle(glw::LocalizedText(item.title));
        setDepth(static_cast<int>(std::clamp<std::int64_t>(props["depth"].asInt(2), 1, Form::maxDepth)));
        setTop(std::size_t(std::clamp<std::int64_t>(props["top"].asInt(), 0, 1000)));
        values_ = chartParts(props["tiles"]);
        updateTree();
        if (fire) setOnLeafClicked([this, fire](std::span<const std::size_t> path) {
            const ChartItem* selected = nullptr;
            auto keys = std::make_shared<fg::ArrayData>();
            for (auto index : path) {
                selected = chartPartAt(values_, selected ? std::string_view(selected->id) : std::string_view{}, index);
                if (!selected) return;
                keys->items.emplace_back(selected->id);
            }
            if (selected) emit(fire, "Tile Clicked", {selected->id, selected->label, selected->value, fg::Value(std::move(keys))});
        });
    }

    void setPartValues(const PartUpdate::Values& changes) {
        if (applyPartValues(values_, changes)) updateTree();
    }
    const std::vector<ChartItem>& parts() const { return values_; }

    void changeValues(const NamedValues& values) {
        if (applyNamedValues(values_, values)) updateTree();
    }

    void replace(std::vector<ChartItem> values, std::vector<glw::TreeMapNode> tree) {
        const auto keys = focusKeys();
        values_ = std::move(values);
        if (usesPaletteColors()) updateTree();
        else setRoot({.children = std::move(tree)});
        restoreFocus(keys);
    }

    void removePart(const std::string& key) {
        const auto keys = focusKeys();
        if (!removeChartBranch(values_, key)) return;
        updateTree();
        restoreFocus(keys);
    }

    void setPartColor(std::string_view key, std::string color) {
        if (setChartPartColor(values_, key, std::move(color))) updateTree();
    }

    bool focusOn(std::string key) {
        if (!key.empty() && std::ranges::none_of(values_, [&](const ChartItem& part) { return part.parent == key; })) return false;
        auto path = chartPartPath(values_, key);
        if (!path) return false;
        setFocus(std::move(*path));
        return true;
    }

    std::vector<std::string> focusKeys() const { return chartFocusKeys(values_, focus()); }
    double partTotal(std::string_view key) const {
        const auto path = chartPartPath(values_, key);
        if (!path) throw fg::ScriptError("TreeMap tile not found: " + std::string(key));
        const auto* node = &TreeMap::root();
        for (const auto index : *path) node = &node->children[index];
        return node->total();
    }
private:
    void onMouse(glw::MouseEvent& event) override {
        const auto depth = focus().size();
        TreeMap::onMouse(event);
        if (focus().size() != depth) emitDrillChanged();
    }
    void onKey(glw::KeyEvent& event) override {
        const auto depth = focus().size();
        TreeMap::onKey(event);
        if (focus().size() != depth) emitDrillChanged();
    }
    void emitDrillChanged() const {
        if (!fire_) return;
        auto keys = focusKeys();
        auto key = keys.empty() ? std::string{} : keys.back();
        auto path = std::make_shared<fg::ArrayData>();
        for (auto& segment : keys) path->items.emplace_back(std::move(segment));
        emit(fire_, "Drill Changed", {std::move(key), static_cast<std::int64_t>(keys.size()), fg::Value(std::move(path))});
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
        return std::ranges::any_of(values_, [](const ChartItem& part) { return part.color.starts_with(themeColorPrefix); });
    }

    std::vector<ChartItem> values_;
    FormEvent fire_;
};

ControlType buttonType() {
    return {.type = "Button", .events = {{"Clicked"}, {"Pressed", {}, true}, {"Released", {}, true}},
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<FormButton>(item, std::move(fire)); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            Commands<FormButton> commands{reg, id, widget, dispatch, "FormButton"};
            commands.add("Set Text", {"Text"}, +[](FormButton& button, std::string text) { button.setText(glw::LocalizedText(std::move(text))); });
            commands.add("Set Enabled", {"Enabled"}, +[](FormButton& button, bool value) { button.setEnabled(value); });
            colorCommand(commands, "Set Accent Color", {"Color"},
                +[](std::string color) { return parseChartColor(color); },
                +[](ColorInput color) { return parseChartColor(colorText(color)); },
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
            colorCommand(commands, "Set Text Color", {"Color"},
                +[](std::string color) { return parseChartColor(color); },
                +[](ColorInput color) { return parseChartColor(colorText(color)); },
                +[](FormLabel& label, ChartColor color) { label.setTextColor(color); });
        },
        .properties = {{"tooltip", "Tooltip", ""}, {"color", "Text color", ""}, {"fontSize", "Font size", 0.0, {}, 0, 96},
                       {"textAlignment", "Text alignment", 0, {"Start", "Center", "End"}}, {"wrap", "Wrap text", false}},
        .setTitle = [](glw::Widget& widget, const std::string& text) { static_cast<FormLabel&>(widget).setCaption(text); },
        .targetType = "FormLabel", .targetLabel = "Label", .target = makeTarget<ValueReference<FormLabel>>};
}

// A search box and a plain edit share a target, including immediate read-after-write.
class TextTarget : public ControlReference {
public:
    TextTarget(glw::Widget& view, UiDispatch dispatch, std::string label)
        : ControlReference(view, std::move(dispatch), std::move(label)), search_(dynamic_cast<FormSearch*>(&view) != nullptr),
          value_(search_ ? static_cast<FormSearch&>(view).valueState() : static_cast<FormLineEdit&>(view).valueState()) {}
    std::string read() const { return value_->read(); }
    void write(std::string text) {
        if (!value_->write(FormLineEdit::normalizeValue(std::move(text)))) return;
        if (search_) refreshValue<FormSearch>();
        else refreshValue<FormLineEdit>();
    }
    static glw::LineEdit& edit(glw::Widget& view) {
        if (auto* search = dynamic_cast<FormSearch*>(&view)) return search->field();
        return static_cast<FormLineEdit&>(view);
    }
private:
    bool search_;
    std::shared_ptr<ControlValue<std::string>> value_;
};

ControlType lineEditType() {
    return {.type = "LineEdit", .events = {{"Text Changed", {{"Text", "string"}}}, {"Submitted", {{"Text", "string"}}}},
        .create = [](const FormItem& item, FormEvent fire) -> std::unique_ptr<glw::Widget> {
            const ControlSettings settings(item);
            if (settings["search"].asBool()) return std::make_unique<FormSearch>(settings, fire);
            return std::make_unique<FormLineEdit>(settings, fire);
        },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            using Echo = glw::LineEdit::EchoMode;
            reg.registerEnum<Echo>("EchoMode", "UI").value("Normal", Echo::Normal)
                .value("Password", Echo::Password).value("No Echo", Echo::NoEcho);
            Commands<glw::Widget, TextTarget> commands{reg, id, widget, dispatch, "FormLineEdit"};
            commands.methods->method("Get Text", &TextTarget::read);
            commands.methods->method("Set Text", &TextTarget::write, {"Text"});
            commands.methods->method("Clear", [](TextTarget& field) { field.write({}); });
            commands.add("Focus", {}, +[](glw::Widget& field) { TextTarget::edit(field).focus(); });
            commands.add("Set Echo Mode", {"Mode"}, +[](glw::Widget& field, Echo mode) { TextTarget::edit(field).setEchoMode(mode); });
            commands.add("Set Placeholder", {"Text"}, +[](glw::Widget& field, std::string text) {
                TextTarget::edit(field).setPlaceholder(glw::LocalizedText(std::move(text)));
            });
            commands.add("Set Enabled", {"Enabled"}, +[](glw::Widget& field, bool enabled) { field.setEnabled(enabled); });
        },
        .properties = {{"search", "Search mode", false}, {"text", "Initial text", ""}, {"placeholder", "Placeholder", ""}, {"tooltip", "Tooltip", ""},
                       {"echoMode", "Echo mode", 0, {"Normal", "Password", "No echo"}}, {"enabled", "Enabled", true}},
        .targetType = "FormLineEdit", .targetLabel = "Line Edit", .target = makeTarget<TextTarget>};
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

ControlType lineType() {
    using Data = std::pair<std::string, std::vector<glw::ChartPoint>>;
    const auto legacyValues = +[](std::vector<double> y) { return numberedPoints(y); };
    const auto setValues = +[](FormLineChart& chart, std::vector<glw::ChartPoint> points) {
        auto& line = chart.ensure(""); line.clear(); line.append(points);
    };
    return {.type = "LineChart", .events = {{"Point Clicked", {{"Series", "string"}, {"Point", "Point2D"}}},
                 {"View Changed", {{"X Min", "float"}, {"X Max", "float"}, {"Y Min", "float"}, {"Y Max", "float"}}, true}},
        .create = [](const FormItem& item, const FormEvent& fire) { return std::make_unique<FormLineChart>(item, fire); },
        .operations = [legacyValues, setValues](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            Commands<FormLineChart> commands{reg, id, widget, dispatch, "FormLineChart", "Charts|Line Chart"};
            if (id.empty()) registerChartCommands(commands);
            commands.validated("Set Values", {"Values"}, legacyValues, setValues);
            if (!id.empty()) commands.validated("SetSeries", {"Values"}, legacyValues, setValues);
            if (id.empty()) {
                reg.mutableFunction("FormLineChart.Set Values")->deprecation =
                    {"0.8.0", "Use Set Series Values with an empty Series."};
                reg.markDirty();
                commands.validated("Set Series Values", {"Series", "Values"}, +[](std::string series, std::vector<fg::Value> values) {
                    return Data{std::move(series), numberedPoints(numericValues(values))};
                }, +[](FormLineChart& chart, Data data) {
                    auto& line = chart.ensure(data.first);
                    line.clear();
                    line.append(data.second);
                });
                reg.mutableFunction("FormLineChart.Set Series Values")->doc =
                    "Replaces a series using X values starting at zero. Leave Series empty to use the first series.";
                struct Sample { std::string series; double x, y; };
                const auto append = +[](FormLineChart& chart, Sample sample) {
                    chart.ensure(sample.series).append(sample.x, sample.y);
                };
                commands.validated("Add Point", {"Series", "X", "Y"}, +[](std::string series, double x, double y) {
                    return Sample{std::move(series), finite(x), finite(y)};
                }, append);
                reg.mutableFunction("FormLineChart.Add Point")->deprecation =
                    {"0.8.0", "Use Add Point with a Point2D. Split the Point pin to reconnect X and Y."};
                commands.validated("Append Point", {"Series", "Point"}, +[](std::string series, fg::Point2D point) {
                    return Sample{std::move(series), finite(point.x), finite(point.y)};
                }, append);
                reg.mutableFunction("FormLineChart.Append Point")->withTitle("Add Point").doc =
                    "Appends one X/Y point. Leave Series empty to use the first series.";
            }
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
            colorCommand(commands, "Set Series Color", {"Series", "Color"},
                +[](std::string id, std::string color) { return std::pair{std::move(id), parseChartColor(color)}; },
                +[](std::string id, ColorInput color) {
                    return std::pair{std::move(id), parseChartColor(colorText(color))};
                },
                +[](FormLineChart& chart, std::pair<std::string, ChartColor> data) {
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
                return std::make_shared<fg::Point2D>(data.x(point), data.y(point));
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
    return {.type = "BarChart", .events = {{"Bar Clicked", {{"Series", "string"}, {"Category Index", "int"},
                                                           {"Category", "string"}, {"Value", "float"}}}},
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<FormBarChart>(item, std::move(fire)); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormBarChart> commands{reg, id, widget, dispatch, "FormBarChart", "Charts|Bar Chart"};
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
            reg.mutableFunction("FormBarChart.Add Category")
                ->withTitle("Append Bar")
                .withKeywords("Add Bar Add Category")
                .withDoc("Appends a new category with one bar. Leave Series empty to use the first series or create one on an empty chart. "
                         "Other series receive zero for the new category.");
            commands.change("Append Category", {"Category", "Values"},
                +[](FormBarChart& chart, std::string category, std::vector<fg::Value> values) {
                    if (values.size() > chart.seriesCount())
                        throw fg::ScriptError("Append Category received more values than the chart has series.");
                    chart.appendCategory(glw::LocalizedText(checkedLevelName(std::move(category))), numericValues(values));
                }, "Appends one category with values in Get Series Keys order. Missing values are zero. "
                   "In Stacked layout, the values form a single stack.");
            reg.mutableFunction("FormBarChart.Append Category")->withKeywords("Append Bar Values Append Stack Add Stacked Bar");
            commands.change("Set Bar Value", {"Series", "Category Index", "Value"},
                +[](FormBarChart& chart, std::string series, std::int64_t index, double value) {
                    chart.setBarValue(std::move(series), index, value);
                }, "Updates a bar at a zero-based category index. Leave Series empty to use the first series.");
            commands.add("Clear Categories", {}, +[](FormBarChart& chart) { chart.setLabels({}); });
            commands.add("Reset View", {}, +[](FormBarChart& chart) { chart.resetView(); });
            colorCommand(commands, "Add Series", {"Series", "Name", "Color"},
                +[](std::string key, std::string name, std::string color) {
                    return Series{checkedLevelName(std::move(key)), std::move(name), parseColor(color)};
                },
                +[](std::string key, std::string name, ColorInput color) {
                    return Series{checkedLevelName(std::move(key)), std::move(name), parseColor(colorText(color))};
                },
                +[](FormBarChart& chart, Series series) { chart.add(series.key, std::move(series.name), series.color); });
            commands.validated("Set Series Values", {"Series", "Values"}, +[](std::string key, std::vector<fg::Value> values) {
                if (!key.empty()) key = checkedLevelName(std::move(key));
                return Values{std::move(key), numericValues(values)};
            }, +[](FormBarChart& chart, Values data) { chart.setSeriesValues(data.first, std::move(data.second)); });
            reg.mutableFunction("FormBarChart.Set Series Values")->doc =
                "Replaces one series in category order. Extra values create numbered categories. Leave Series empty to use the first series.";
            commands.add("Set Series Visible", {"Series", "Visible"}, +[](FormBarChart& chart, std::string key, bool visible) {
                if (const auto series = chart.indexOf(key)) chart.setSeriesVisible(*series, visible);
            });
            commands.read("Get Category Count", {}, +[](const FormBarChart& chart) { return std::int64_t(chart.categoryCount()); });
            commands.read("Get Categories", {}, +[](const FormBarChart& chart) { return chart.categoryNames(); });
            commands.read("Get Category Name", {"Index"}, +[](const FormBarChart& chart, std::int64_t index) {
                return chart.category(chartIndex(index, chart.categoryCount(), "Category index is out of range.")).source;
            });
            commands.read("Get Series Count", {}, +[](const FormBarChart& chart) { return std::int64_t(chart.seriesCount()); });
            commands.read("Get Series Keys", {}, +[](const FormBarChart& chart) { return chart.keys(); });
            commands.read("Get Bar Value", {"Series", "Category Index"}, +[](const FormBarChart& chart, std::string key, std::int64_t index) {
                const auto series = chart.indexOf(key);
                if (!series) throw fg::ScriptError("Bar series not found: " + key);
                return chart.value(*series, chartIndex(index, chart.categoryCount(), "Category index is out of range."));
            }, "Returns the series value at a zero-based category index. Leave Series empty to read the first series.");
        },
        .properties = chartProperties({{"barLayout", "Bar layout", 0, {"Grouped", "Stacked", "Percent"}},
            {"orientation", "Orientation", 0, {"Vertical", "Horizontal"}},
            {"visibleCategories", "Visible categories", 0, {}, 0, 100000},
            {"historyCapacity", "History capacity", 0, {}, 0, 100000},
            {"categories", "Categories", fg::Json::array()}}),
        .setTitle = [](glw::Widget& widget, const std::string& title) { static_cast<FormBarChart&>(widget).setTitle(glw::LocalizedText(title)); },
        .targetType = "FormBarChart", .targetLabel = "Bar Chart", .target = makeTarget<TypedControlReference<FormBarChart>>};
}

ControlType pieType() {
    using Data = std::pair<std::vector<ChartItem>, std::vector<glw::PieSlice>>;
    const auto replace = +[](FormPieChart& chart, Data data) { chart.replace(std::move(data.first), std::move(data.second)); };
    return {.type = "PieChart", .events = {{"Slice Clicked", {{"Key", "string"}, {"Label", "string"}, {"Value", "float"},
                                                             {"Path", "array<string>"}}},
                 {"Drill Changed", {{"Key", "string"}, {"Depth", "int"}, {"Path", "array<string>"}}, true}},
        .create = [](const FormItem& item, const FormEvent& fire) { return std::make_unique<FormPieChart>(item, fire); },
        .operations = [replace](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            Commands<FormPieChart> commands{reg, id, widget, dispatch, "FormPieChart", "Charts|Pie Chart"};
            if (id.empty()) {
                registerChartCommands(commands);
                commands.add("Set Top Slices", {"Count"}, +[](FormPieChart& chart, int count) {
                    chart.setTop(std::size_t(std::max(0, count)));
                });
            }
            commands.read("Get Slices", {}, +[](const FormPieChart& chart) { return chartSnapshot(chart.parts()); },
                "Returns a copy of all items, including nested items, for Set Slices or Set Tiles.");
            commands.validated("Set Slices", {"Slices"}, +[](ChartItems items) {
                auto values = unpackChartItems(items);
                auto tree = pieTree(values);
                return Data{std::move(values), std::move(tree)};
            }, replace);
            if (!id.empty()) commands.validated("SetSeries", {"Values"}, +[](std::vector<double> numbers) {
                std::vector<ChartItem> values;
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
                reg.mutableFunction("FormPieChart.Set Slice Value")->deprecation =
                    {"0.8.0", "Use Set Slice Value with a path. It also creates missing slices."};
                reg.markDirty();
                commands.add("Remove Slice", {"Key"}, +[](FormPieChart& chart, std::string key) { chart.removePart(key); });
                commands.add("Clear Slices", {}, +[](FormPieChart& chart) { chart.replace({}, {}); });
                colorCommand(commands, "Set Slice Color", {"Key", "Color"},
                    partColor,
                    +[](std::string key, ColorInput color) {
                        return std::pair{std::move(key), colorText(color)};
                    },
                    +[](FormPieChart& chart, std::pair<std::string, std::string> data) {
                        chart.setPartColor(data.first, std::move(data.second));
                    });
            }
            commands.add("Set Focus", {"Key"}, +[](FormPieChart& chart, std::string id) { chart.drillTo(std::move(id)); });
            commands.add("Go Up", {}, +[](FormPieChart& chart) { chart.zoomOut(); });
            commands.read("Get Slice Count", {}, +[](const FormPieChart& chart) { return std::int64_t(chart.parts().size()); },
                "Counts all slices, including nested slices.");
            commands.read("Get Slice Keys", {}, +[](const FormPieChart& chart) { return partKeys(chart.parts()); });
            commands.read("Get Slice Value", {"Key"}, +[](const FormPieChart& chart, std::string key) {
                return partValue(chart.parts(), key);
            }, "Returns the stored value of the slice.");
            commands.read("Get Slice Total", {"Key"}, +[](const FormPieChart& chart, std::string key) { return chart.partTotal(key); },
                "Sums the nonnegative leaf values of the branch. Leave Key empty for the entire pie.");
            commands.read("Get Focus Path", {}, +[](const FormPieChart& chart) { return chart.focusKeys(); },
                "Returns the keys of the current drill-down path, or an empty array at the root.");
        },
        .properties = chartProperties({{"shares", "Show percentages", true}, {"hole", "Donut hole (%)", 0.0, {}, 0, 90},
            {"totalLabel", "Total label", "", {}, 0, 100, true}, {"angle", "Start angle", -90.0, {}, -360, 360, true},
            {"rings", "Rings", 0, {}, 0, 6, true}, {"top", "Top slices (0 = all)", 0, {}, 0, 1000, true}}),
        .setTitle = [](glw::Widget& widget, const std::string& title) { static_cast<FormPieChart&>(widget).setTitle(glw::LocalizedText(title)); },
        .targetType = "FormPieChart", .targetLabel = "Pie", .target = makeTarget<TypedControlReference<FormPieChart>>};
}

ControlType treeMapType() {
    using Data = std::pair<std::vector<ChartItem>, std::vector<glw::TreeMapNode>>;
    return {.type = "TreeMap", .events = {{"Tile Clicked", {{"Key", "string"}, {"Label", "string"}, {"Value", "float"},
                                                         {"Path", "array<string>"}}},
                                         {"Drill Changed", {{"Key", "string"}, {"Depth", "int"}, {"Path", "array<string>"}}, true}},
        .create = [](const FormItem& item, const FormEvent& fire) { return std::make_unique<FormTreeMap>(item, fire); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<FormTreeMap> commands{reg, id, widget, dispatch, "FormTreeMap", "Charts|TreeMap"};
            commands.add("Set Title", {"Title"}, +[](FormTreeMap& chart, std::string title) {
                chart.setTitle(glw::LocalizedText(std::move(title)));
            });
            commands.add("Set Top Tiles", {"Count"}, +[](FormTreeMap& chart, int count) {
                chart.setTop(std::size_t(std::max(0, count)));
            });
            commands.read("Get Tiles", {}, +[](const FormTreeMap& chart) { return chartSnapshot(chart.parts()); },
                "Returns a copy of all items, including nested items, for Set Slices or Set Tiles.");
            commands.validated("Set Tiles", {"Tiles"}, +[](ChartItems items) {
                auto values = unpackChartItems(items);
                auto tree = tileTree(values, [](std::size_t) -> std::optional<glw::Color> { return {}; });
                return Data{std::move(values), std::move(tree)};
            }, +[](FormTreeMap& chart, Data data) { chart.replace(std::move(data.first), std::move(data.second)); });
            commands.add("Remove Tile", {"Key"}, +[](FormTreeMap& chart, std::string key) { chart.removePart(key); });
            commands.add("Clear Tiles", {}, +[](FormTreeMap& chart) { chart.replace({}, {}); });
            colorCommand(commands, "Set Tile Color", {"Key", "Color"},
                partColor,
                +[](std::string key, ColorInput color) {
                    return std::pair{std::move(key), colorText(color)};
                },
                +[](FormTreeMap& chart, std::pair<std::string, std::string> data) {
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
            }, "Returns the stored value of the tile.");
            commands.read("Get Tile Total", {"Key"}, +[](const FormTreeMap& chart, std::string key) { return chart.partTotal(key); },
                "Sums the nonnegative leaf values of the branch. Leave Key empty for the entire TreeMap.");
            commands.read("Get Focus Path", {}, +[](const FormTreeMap& chart) { return chart.focusKeys(); },
                "Returns the keys of the current drill-down path, or an empty array at the root.");
        },
        .properties = {{"titleLocation", "Title location", 0, {"Top", "Bottom"}},
                       {"titleAlignment", "Title alignment", 0, {"Start", "Center", "End"}},
                       {"top", "Top tiles (0 = all)", 0, {}, 0, 1000, true},
                       {"depth", "Visible levels", 2, {}, 1, Form::maxDepth}},
        .setTitle = [](glw::Widget& widget, const std::string& title) { static_cast<FormTreeMap&>(widget).setTitle(glw::LocalizedText(title)); },
        .targetType = "FormTreeMap", .targetLabel = "TreeMap", .target = makeTarget<TypedControlReference<FormTreeMap>>};
}

fg::NodeDef chartCommand(const char* id, const char* title, const char* target, const char* doc) {
    fg::NodeDef node;
    node.id = id;
    node.title = title;
    const std::string_view type(target);
    node.category = type == "FormLineChart" ? "Charts|Line Chart" :
                    type == "FormPieChart" ? "Charts|Pie Chart" : "Charts|TreeMap";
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
        target->template setPart<Chart>(std::move(path), value);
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
    auto series = batchNode("form.chart.set-named-series", "Set Named Series", "FormLineChart", "array<any>",
        "Add an input for each series in Details. Use the series key as the pin name. Supply an array of Y values or Point2D values.");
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
                else if (const auto point = context.registry().unwrap<fg::Point2D>(value))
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
    static const ControlCatalog types{buttonType(), labelType(), lineEditType(), checkBoxType(), radioButtonType(), comboBoxType(), spinBoxType(), progressBarType(), sliderType(),
                                      tableViewType(), textEditType(), listViewType(), treeViewType(), imageType(), menuBarType(), toolBarType(), statusBarType(),
                                      spacerType(), separatorType(),
                                      dateEditType(), timeEditType(), colorPickerType(), componentType(), canvasType(),
                                      lineType(), barType(), pieType(), treeMapType(), gaugeType(), sparklineType(),
                                      scatterType(), heatMapType(), histogramType()};
    return types;
}

glw::Icon resourceIcon(const fg::Json& resource) {
    const auto svg = resource["svg"].asString();
    if (svg.empty()) return {};
    try { return glw::Icon::fromSvg(svg); }
    catch (const std::exception&) { return {}; }
}

std::optional<glw::Color> propertyColor(std::string_view text, const glw::UiContext& ui) {
    try { return resolveColor(parseChartColor(text), &ui); }
    catch (const fg::ScriptError&) { return {}; }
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

static const ControlType& panelType() {
    using Panel = glw::CollapsiblePanel;
    static const ControlType type{.type = "CollapsiblePanel", .events = {{"Toggled", {{"Expanded", "bool"}}}},
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<Panel> commands{reg, id, widget, dispatch, "FormCollapsiblePanel"};
            commands.add("Set Expanded", {"Expanded"}, +[](Panel& panel, bool expanded) { panel.setExpanded(expanded); });
            commands.add("Set Title", {"Title"}, +[](Panel& panel, std::string title) { panel.setTitle(glw::LocalizedText(title)); });
            commands.read("Is Expanded", {}, +[](const Panel& panel) { return panel.expanded(); });
        },
        .targetType = "FormCollapsiblePanel", .targetLabel = "Collapsible Panel", .target = makeTarget<TypedControlReference<Panel>>};
    return type;
}

fg::Value FormBindings::target(const std::string& key) const {
    if (auto it = controls.find(key); it != controls.end()) return it->second;
    if (auto it = timers.find(key); it != timers.end()) return it->second;
    if (otherControl) return otherControl(key);
    throw fg::ScriptError("Form control is unavailable: " + key);
}

static const ControlType* itemType(const FormItem& item) {
    return item.control() ? &findControl(standardControls(), item.control()->type) :
        item.layout()->groupBox ? &groupBoxType() :
        item.layout()->kind == LayoutKind::Splitter ? &splitterType() :
        item.layout()->kind == LayoutKind::Tabs ? &tabViewType() : item.layout()->panelExpanded ? &panelType() : nullptr;
}

bool hasLocalActions(const FormItem& item) {
    const auto& rows = item.control()->properties["menus"];
    if (!rows.isArray()) return true; // Legacy bars have a default local Open command.
    const auto contains = [](auto& self, const fg::Json& entries) -> bool {
        for (const auto& row : entries.items()) {
            if (row.has("id") && row["action"].asString().empty()) return true;
            if (self(self, row["items"])) return true;
        }
        return false;
    };
    return contains(contains, rows);
}

EmbeddedEvents embeddedEvents(const FormProject& project, const PluginForms& plugins,
                              const std::string& active, const Form* edited) {
    EmbeddedEvents result;
    for (const auto& [owner, stored] : project.forms) {
        const auto& host = edited && active == owner ? *edited : stored;
        host.forEachControl([&](const FormItem& slot) {
            if (slot.control()->type != "UserControl") return;
            const auto source = slot.control()->properties["source"].asString();
            const bool local = source.starts_with("form:");
            const Form* child = nullptr;
            if (local) {
                const auto found = project.forms.find(source.substr(5));
                if (found == project.forms.end()) return;
                child = edited && active == found->first ? edited : &found->second;
            } else if (source.starts_with("plugin:")) {
                try {
                    const auto& package = plugins.preview(source);
                    child = &package.forms.at(package.startup);
                } catch (const std::exception&) {
                    // Let the preview and project validator report the missing or invalid component.
                    return;
                }
            }
            if (!child) return;
            const auto prefix = formKey(owner, slot.id) + ".";
            child->forEachItem([&](const FormItem& item) {
                const auto* type = itemType(item);
                if (!type || type->events.empty()) return;
                if (item.layout() && item.layout()->kind == LayoutKind::Tabs && !item.layout()->showTabs) return;
                if ((type->type == "MenuBar" || type->type == "ToolBar") && !hasLocalActions(item)) return;
                const auto& title = item.displayTitle();
                const auto label = title.empty() || title == item.id ? item.id : title + " (" + item.id + ")";
                for (const auto& event : type->events) {
                    EmbeddedEvent desc{item.id, label, local ? formKey(source.substr(5), item.id) : std::string{},
                                       event.name, event.parameters};
                    // Plugin forms own a different registry. Never export a native object across that boundary.
                    if (local) desc.parameters.emplace_back("Sender", item.dock ? "FormDockWidget" : type->targetType ? type->targetType : "FormControl");
                    result.emplace(prefix + item.id + "." + event.name, std::move(desc));
                }
            });
        });
    }
    return result;
}

void bindEmbeddedEvent(fg::Registry& reg, const std::string& key, const EmbeddedEvent& event) {
    BindingSource scope(reg);
    reg.addTransientEvent(key, event.parameters);
}

void bindItem(fg::Registry& reg, const FormItem& item, glw::Widget* widget, const UiDispatch& dispatch, FormBindings* bindings) {
    const auto* type = itemType(item);
    BindingSource scope(reg);
    if (type) type->bind(reg, item, widget, dispatch);
    else bindLegacyVisibility(reg, item.id, widget, dispatch);

    reg.addHostVariable(item.id, item.displayTitle().empty() ? item.id : item.displayTitle(),
        item.dock ? "FormDockWidget" : type && type->targetType ? type->targetType : "FormControl",
        [id = item.id](fg::Instance& instance) -> fg::Value {
            if (const auto* state = static_cast<const FormBindings*>(instance.userData())) return state->target(id);
            throw fg::ScriptError("Form control is unavailable: " + id);
        }, item.dock ? "Dock Widget" : type && type->targetLabel ? type->targetLabel : "Layout");
    if (widget && bindings) attachItem(reg, item, *widget, dispatch, *bindings, item.id);
}

void attachItem(fg::Registry& reg, const FormItem& item, glw::Widget& widget, const UiDispatch& dispatch,
                FormBindings& bindings, const std::string& key) {
    const auto* type = itemType(item);
    if (item.dock) bindings.controls.emplace(key, makeTarget<TypedControlReference<FormDockContent>>(reg, item, widget, dispatch));
    else bindings.controls.emplace(key, type && type->target ? type->target(reg, item, widget, dispatch)
                                                           : makeTarget<ControlReference>(reg, item, widget, dispatch));
}

void registerFormNodes(fg::Registry& reg, bool standalone) {
    registerDialogs(reg);
    if (standalone) {
        reg.addEvent("Form.Opened");
        reg.addEvent("Form.Closed", {{"Exit Code", "int"}, {"Instance", "FormInstance"}});
        reg.addEvent("Form.Message", {{"Message", "string"}});
    }
    registerActions(reg);
    fg::standard::registerExitNode(reg);
    // Saved forms already use std.exit for Close Form. Keep its local semantics.
    auto& close = *reg.mutableNode("std.exit");
    auto exit = close;
    close.title = "Close Form";
    close.keywords = "close window dialog accept cancel";
    close.doc = "Closes Current Form and ends this event, or requests closing the newest open window of the selected form "
                "and continues through Then. Closing the last window ends the application. "
                "In a custom dialog, 0 accepts and any other code cancels. An embedded form reports Exited.";
    close.pins = {fg::execIn(), fg::execOut(), fg::dataIn("Form", "string", fg::Value("")),
                  fg::dataIn("Exit Code", "int", fg::Value(0))};
    close.run = [](fg::NodeCtx& c) {
        const auto form = static_cast<FormBindings*>(c.instance().userData());
        const auto target = c.inString(0);
        const auto code = static_cast<int>(c.inInt(1));
        if (target.empty() || (form && target == "form:" + form->formId)) {
            c.exit(code);
            return;
        }
        if (!form || !form->closeForm) throw fg::ScriptError("Closing another form requires a running project.");
        form->closeForm(target, code);
        c.next(0);
    };
    exit.id = "form.exit";
    exit.doc = "Stops the entire application and closes all its forms and dialogs. "
               "In FlowStudio this ends only Preview. The standalone runner returns Exit Code.";
    exit.run = [](fg::NodeCtx& c) {
        const auto code = static_cast<int>(c.inInt(0));
        if (auto* form = static_cast<FormBindings*>(c.instance().userData())) form->exitApplication = true;
        c.exit(code);
    };
    reg.addNode(std::move(exit));
    // ChartPoint used to expose writable properties. Keep these two old
    // node IDs available to saved forms without offering setters on Point2D.
    for (const std::string axis : {"X", "Y"}) {
        fg::NodeDef setter;
        setter.id = "set:ChartPoint." + axis;
        setter.title = "Set " + axis;
        setter.deprecation = {"0.8.0", "Use Make Point and assign the new Point2D."};
        setter.mutatesFirstInput = true;
        setter.pins = {fg::execIn(), fg::execOut(), fg::modifies(fg::dataIn("Target", "Point2D")), fg::dataIn(axis, "float")};
        setter.run = [x = axis == "X"](fg::NodeCtx& c) {
            auto point = c.registry().unwrap<fg::Point2D>(c.in(0));
            if (!point) c.error("Missing chart point.");
            (x ? point->x : point->y) = finite(c.inFloat(1));
        };
        reg.addNode(std::move(setter));
    }
    reg.registerClass<ChartItem>("ChartItem", "Charts").property("Key", &ChartItem::id).property("Label", &ChartItem::label)
        .property("Value", &ChartItem::value).accessor("Color", [](const ChartItem& item) -> ColorInput {
            if (item.color.empty()) return {};
            return std::make_shared<fg::Color>(fg::Color::parse(item.color));
        }, [](ChartItem& item, ColorInput color) { item.color = colorText(color); })
        .property("Parent", &ChartItem::parent);
    reg.registerClass<ControlReference>("FormControl", "UI")
        .toString([](const ControlReference& target) { return target.label(); })
        .method("Set Visible", [](ControlReference& target, bool visible) {
            target.update<glw::Widget>([visible](glw::Widget& widget) {
                if (auto* dock = dynamic_cast<FormDockContent*>(&widget)) dock->setPanelVisible(visible);
                else if (auto* bar = dynamic_cast<FormToolBar*>(&widget); bar && bar->setPanelVisible) bar->setPanelVisible(visible);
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
        if (control.operations) control.operations(reg, {}, nullptr, {});
    tabViewType().operations(reg, {}, nullptr, {});
    splitterType().operations(reg, {}, nullptr, {});
    groupBoxType().operations(reg, {}, nullptr, {});
    panelType().operations(reg, {}, nullptr, {});
    registerSetPartValue<FormPieChart>(reg, "m:FormPieChart.Set Slice", "Set Slice Value", "FormPieChart",
        "Adds or updates a pie slice. In Details, increase Path Levels to add a name pin for each nested level.");
    registerSetPartValue<FormTreeMap>(reg, "m:FormTreeMap.Set Tile Value", "Set Tile Value", "FormTreeMap",
        "Adds or updates a TreeMap tile. In Details, increase Path Levels to add a name pin for each nested level.");
    registerChartBatches(reg);
    for (const bool random : {false, true}) {
        registerPaletteColor(reg, random, false);
        registerPaletteColor(reg, random, true);
    }
    reg.addFunction("Charts.Points From Columns", [](std::vector<fg::Value> x, std::vector<fg::Value> y) {
        if (x.size() != y.size()) throw fg::ScriptError("X and Y must have the same number of values.");
        std::vector<std::shared_ptr<fg::Point2D>> points;
        points.reserve(x.size());
        for (std::size_t i = 0; i < x.size(); ++i) points.push_back(std::make_shared<fg::Point2D>(chartNumber(x[i]), chartNumber(y[i])));
        return points;
    }, {"X", "Y"}).makePure().withCategory("Charts|Data").withResultName("Points");
    reg.addFunction("Charts.Make Chart Item", [](std::string key, std::string label, double value, ColorInput color, std::string parent) {
        return makeChartItem(std::move(key), std::move(label), value, colorText(color), std::move(parent));
    }, {"Key", "Label", "Value", "Color", "Parent"})
        .makePure().withCategory("Charts|Data").withResultName("Item").withKeywords("pie slice treemap tile")
        .withDoc("Builds a pie slice or TreeMap tile. Use a unique key. Leave Parent empty for a root item.");
    reg.addFunction("Charts.Chart Items From Columns", chartItemsFromColumns, {"Keys", "Values", "Labels", "Parents"})
        .makePure().withCategory("Charts|Data").withResultName("Items").withKeywords("pie slices treemap tiles")
        .withDoc("Builds data for Set Slices and Set Tiles. Labels and parent keys are optional.");

    // Keep the 0.7 IDs and pin names. These definitions share the new
    // implementation, including its validation and snapshot semantics.
    const auto legacy = [&](std::string id, const std::string& current, std::string title,
                            std::string replacement, std::string output = {}) {
        const auto* source = reg.findNode(current);
        if (!source) throw std::logic_error("Missing replacement node: " + current);
        auto node = *source;
        node.id = std::move(id);
        node.generated = false;
        node.title = std::move(title);
        node.deprecation = {"0.8.0", "Use " + replacement + "."};
        if (!output.empty()) node.pins.back().name = std::move(output);
        reg.addNode(std::move(node));
    };
    legacy("fn:Charts.Make Point", "fn:Graphics.Make Point", "Make Point", "Graphics > Make Point");
    legacy("cast:ChartPoint", "cast:Point2D", "Cast To ChartPoint", "Cast To Point2D", "As ChartPoint");
    for (const std::string axis : {"X", "Y"})
        legacy("get:ChartPoint." + axis, "get:Point2D." + axis, "Get " + axis, "Point2D > Get " + axis);
    for (const std::string part : {"Slice", "Tile"}) {
        const std::string type = part == "Slice" ? "PieSlice" : "TreeMapTile";
        reg.addFunction("Charts.Make " + part, makeChartItem, {"Key", "Label", "Value", "Color", "Parent"})
            .makePure().withCategory("Charts|Data").withResultName(part).deprecation = {"0.8.0", "Use Make Chart Item."};
        legacy("fn:Charts." + part + "s From Columns", "fn:Charts.Chart Items From Columns",
               part + "s From Columns", "Chart Items From Columns", part + "s");
        legacy("cast:" + type, "cast:ChartItem", "Cast To " + type, "Cast To ChartItem", "As " + type);
        fg::NodeDef get;
        get.id = "get:" + type + ".Color";
        get.title = "Get Color";
        get.pure = true;
        get.style = fg::NodeStyle::Pure;
        get.deprecation = {"0.8.0", "Use ChartItem > Get Color."};
        get.pins = {fg::reads(fg::dataIn("Target", "ChartItem")), fg::dataOut("Color", "string")};
        get.run = [](fg::NodeCtx& c) {
            auto item = c.registry().unwrap<ChartItem>(c.in(0));
            if (!item) c.error("Missing chart item.");
            c.out(0, item->color);
        };
        reg.addNode(std::move(get));
        fg::NodeDef set;
        set.id = "set:" + type + ".Color";
        set.title = "Set Color";
        set.mutatesFirstInput = true;
        set.deprecation = {"0.8.0", "Use ChartItem > Set Color."};
        set.pins = {fg::execIn(), fg::execOut(), fg::modifies(fg::dataIn("Target", "ChartItem")), fg::dataIn("Color", "string")};
        set.run = [](fg::NodeCtx& c) {
            auto item = c.registry().unwrap<ChartItem>(c.in(0));
            if (!item) c.error("Missing chart item.");
            item->color = c.inString(1);
        };
        reg.addNode(std::move(set));
        for (const std::string field : {"Key", "Label", "Value", "Parent"}) {
            legacy("get:" + type + "." + field, "get:ChartItem." + field, "Get " + field, "ChartItem > Get " + field);
            legacy("set:" + type + "." + field, "set:ChartItem." + field, "Set " + field, "ChartItem > Set " + field);
        }
    }
}

}
