// SPDX-License-Identifier: GPL-3.0-only
#include "ControlColors.hpp"
#include "ControlText.hpp"
#include "DynamicControls.hpp"
#include "Utf8.hpp"
#include <GLWidgets/Widgets/Layout.hpp>
#include <cmath>
#include <mutex>
#include <GLWidgets/Widgets/Button.hpp>
#include <GLWidgets/Widgets/CheckBox.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/ProgressBar.hpp>
#include <GLWidgets/Widgets/LineEdit.hpp>
#include <GLWidgets/Widgets/SearchField.hpp>

namespace flowgui::controls {
namespace {
void applyOverflow(glw::Label& caption, TextOverflow mode, std::int64_t lines) {
    const bool wrap = mode == TextOverflow::Wrap;
    caption.setWrap(wrap);
    caption.setElide(wrap || mode == TextOverflow::Ellipsis);
    caption.setMaxLines(wrap && lines > 0 ? static_cast<std::size_t>(lines) : 0);
}

void configureCaption(glw::Label& caption, const fg::Json& properties, int alignment) {
    configureTextPlacement(caption, properties, alignment);
    caption.setLineSpacing(lineSpacing(properties["lineSpacing"].asFloat(1)));
    if (properties["textOverflow"].isNull() && properties["maxLines"].isNull()) {
        // Existing labels allowed both flags. Wrapping took precedence.
        caption.setWrap(properties["wrap"].asBool());
        caption.setElide(properties["elide"].asBool());
    } else {
        applyOverflow(caption, textOverflow(properties), properties["maxLines"].asInt());
    }
}

template<class Widget, class Target, class Access = std::identity>
void addCaptionCommands(Commands<Widget, Target>& commands, Access access = {}) {
    if (!commands.methods) return;
    addTextPlacement(commands, access);
    addLineSpacing(commands, access);
    commands.add("Set Text Overflow", {"Mode", "Max Lines"}, +[](Widget& widget, TextOverflow mode, std::int64_t lines) {
        applyOverflow(Access{}(widget), mode, lines);
    });
    commands.methods->describe("Clip, shorten with an ellipsis or wrap the caption. Max Lines limits wrapping. Zero uses the available height.")
        .keywords("wrap elide ellipsis truncate caption");
}

class FormButton final : public glw::Button {
public:
    FormButton(const FormItem& item, FormEvent fire)
        : Button(glw::LocalizedText(item.title), [fire] { emit(fire, "Clicked"); }), fire_(std::move(fire)) {
        const ControlSettings props(item);
        configureCaption(label(), item.control()->properties, 1);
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
            label().setStretch(1);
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
        if (const auto inkOverride = textColorOverride())
            style.text = {*inkOverride, *inkOverride, *inkOverride, *inkOverride, style.text.disabled};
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
        : ValueWidget({.text = glw::LocalizedText(item.title)}, item.title) {
        configureCaption(*this, item.control()->properties, 0);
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

    Value read() const { requireValid(); return value_->read(); }
    void write(Value value) {
        requireValid();
        // A following Logic node can read the new value before the UI applies it.
        if (value_->write(Widget::normalizeValue(std::move(value)))) refreshValue<Widget>();
    }
private:
    std::shared_ptr<ControlValue<Value>> value_;
};

} // namespace

void setControlFontSize(glw::Widget& widget, double size) {
    if (!std::isfinite(size)) return;
    const float value = static_cast<float>(std::clamp(size, 0., 96.));
    widget.setFontSizeOverride(value);
}

void setControlTextColor(glw::Widget& widget, ChartColor color) {
    if (auto* label = dynamic_cast<FormLabel*>(&widget)) label->setTextColor(color);
    else widget.setTextColorOverride(resolveColor(color, widget.root() ? &widget.root()->context() : nullptr));
}

ControlType buttonType() {
    return {.type = "Button", .events = {{"Clicked"}, {"Pressed", {}, true}, {"Released", {}, true}},
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<FormButton>(item, std::move(fire)); },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            Commands<FormButton> commands{reg, id, widget, dispatch, "FormButton"};
            addCaptionCommands(commands, [](FormButton& button) -> glw::Label& { return button.label(); });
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
            addCaptionCommands(commands);
            commands.add("Set Font Size", {"Size"}, +[](FormLabel& label, double size) {
                setControlFontSize(label, size);
            });
            commands.methods->describe("Set the font size in device-independent pixels. Zero follows the theme.");
            commands.add("Set Wrap Text", {"Wrap"}, +[](FormLabel& label, bool wrap) { label.setWrap(wrap); });
            commands.add("Set Elide", {"Elide"}, +[](FormLabel& label, bool elide) { label.setElide(elide); });
            commands.methods->describe("Shorten a single line with an ellipsis. Wrapping takes precedence.");
            colorCommand(commands, "Set Text Color", {"Color"},
                +[](std::string color) { return parseChartColor(color); },
                +[](ColorInput color) { return parseChartColor(colorText(color)); },
                +[](FormLabel& label, ChartColor color) { label.setTextColor(color); });
        },
        .properties = {{"tooltip", "Tooltip", ""}, {"color", "Text color", ""}, {"fontSize", "Font size", 0.0, {}, 0, 96}},
        .setTitle = [](glw::Widget& widget, const std::string& text) { static_cast<FormLabel&>(widget).setCaption(text); },
        .targetType = "FormLabel", .targetLabel = "Label", .target = makeTarget<ValueReference<FormLabel>>};
}

// A search box and a plain edit share a target, including immediate read-after-write.
class TextTarget : public ControlReference {
public:
    TextTarget(glw::Widget& view, UiDispatch dispatch, std::string label)
        : ControlReference(view, std::move(dispatch), std::move(label)), search_(dynamic_cast<FormSearch*>(&view) != nullptr),
          value_(search_ ? static_cast<FormSearch&>(view).valueState() : static_cast<FormLineEdit&>(view).valueState()) {}
    std::string read() const { requireValid(); return value_->read(); }
    void write(std::string text) {
        requireValid();
        if (!value_->write(FormLineEdit::normalizeValue(std::move(text)))) return;
        if (search_) refreshValue<FormSearch>();
        else refreshValue<FormLineEdit>();
    }
    static glw::LineEdit& edit(glw::Widget& view) {
        if (auto* search = dynamic_cast<FormSearch*>(&view)) return search->field();
        return static_cast<FormLineEdit&>(view);
    }
    static const glw::LineEdit& edit(const glw::Widget& view) {
        if (auto* search = dynamic_cast<const FormSearch*>(&view)) return search->field();
        return static_cast<const FormLineEdit&>(view);
    }
private:
    bool search_;
    std::shared_ptr<ControlValue<std::string>> value_;
};

ControlType lineEditType() {
    return {.type = "LineEdit", .events = {{"Text Changed", {{"Text", "string"}}}, {"Submitted", {{"Text", "string"}}}},
        .create = [](const FormItem& item, FormEvent fire) -> std::unique_ptr<glw::Widget> {
            const ControlSettings settings(item);
            std::unique_ptr<glw::Widget> view;
            if (settings["search"].asBool()) view = std::make_unique<FormSearch>(settings, fire);
            else view = std::make_unique<FormLineEdit>(settings, fire);
            configureTextPlacement(TextTarget::edit(*view), item.control()->properties);
            return view;
        },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            using Echo = glw::LineEdit::EchoMode;
            reg.registerEnum<Echo>("EchoMode", "UI").value("Normal", Echo::Normal)
                .value("Password", Echo::Password).value("No Echo", Echo::NoEcho);
            Commands<glw::Widget, TextTarget> commands{reg, id, widget, dispatch, "FormLineEdit"};
            addTextPlacement(commands, [](glw::Widget& view) -> glw::LineEdit& { return TextTarget::edit(view); });
            commands.methods->method("Get Text", &TextTarget::read);
            commands.methods->method("Set Text", &TextTarget::write, {"Text"});
            commands.methods->method("Clear", [](TextTarget& field) { field.write({}); });
            commands.add("Select All", {}, +[](glw::Widget& field) { TextTarget::edit(field).selectAll(); });
            commands.add("Set Selection", {"Start", "Length"}, +[](glw::Widget& field, std::int64_t start, std::int64_t length) {
                auto& edit = TextTarget::edit(field);
                const std::string_view text = edit.text();
                const auto first = fg::utf8::offset(text, static_cast<std::size_t>(std::max<std::int64_t>(0, start)));
                edit.select(first, length < 0 ? text.size() :
                    first + fg::utf8::offset(text.substr(first), static_cast<std::size_t>(length)));
            });
            commands.methods->describe("Start is a zero-based character index. A negative Length selects to the end.");
            commands.read("Get Selected Text", {}, +[](const glw::Widget& field) {
                const auto& edit = TextTarget::edit(field);
                const auto [start, end] = edit.selection();
                return edit.text().substr(start, end - start);
            });
            commands.read("Get Selection Start", {}, +[](const glw::Widget& field) {
                const auto& edit = TextTarget::edit(field);
                return static_cast<std::int64_t>(fg::utf8::index(edit.text(), edit.selection().first));
            });
            commands.read("Get Selection Length", {}, +[](const glw::Widget& field) {
                const auto& edit = TextTarget::edit(field);
                const auto [start, end] = edit.selection();
                return static_cast<std::int64_t>(fg::utf8::length(std::string_view(edit.text()).substr(start, end - start)));
            });
            commands.change("Replace Selection", {"Text"}, +[](glw::Widget& field, std::string text) {
                auto& edit = TextTarget::edit(field);
                const auto [start, end] = edit.selection();
                text = FormLineEdit::normalizeValue(std::move(text));
                const auto caret = start + text.size();
                edit.setText(std::string(edit.text()).replace(start, end - start, text));
                if (auto* search = dynamic_cast<FormSearch*>(&field)) search->valueState()->write(edit.text());
                else static_cast<FormLineEdit&>(field).valueState()->write(edit.text());
                edit.select(caret, caret);
            }, "Replace the selected characters, or insert text at the caret.");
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

void registerStackCommands(fg::Registry& reg) {
    reg.registerClass<StackReference>("FormStackLayout", "UI")
        .base<ControlReference>()
        .toString([](const StackReference& target) { return target.label(); })
        .method("Add Horizontal Layout", [](StackReference& host) { return host.append<StackReference>("Horizontal"); })
        .method("Add Vertical Layout", [](StackReference& host) { return host.append<StackReference>("Vertical"); })
        .method("Add Label", [](StackReference& host, std::string text) {
            return host.append<ValueReference<FormLabel>>("Label", std::move(text));
        }, {"Text"})
        .method("Add Button", [](StackReference& host, std::string text, std::string key) {
            return host.append<TypedControlReference<FormButton>>("Button", std::move(text), std::move(key));
        }, {"Text", "Key"}).describe("Button Clicked on the original layout receives this Key, even for nested rows.")
        .method("Add Line Edit", [](StackReference& host, std::string text, std::string key) {
            return host.append<TextTarget>("LineEdit", std::move(text), std::move(key));
        }, {"Text", "Key"}).describe("Text Changed and Submitted on the original layout receive Key and Text.")
        .method("Add Check Box", [](StackReference& host, std::string text, std::string key, bool checked) {
            return host.append<ValueReference<FormCheckBox>>("CheckBox", std::move(text), std::move(key), checked);
        }, {"Text", "Key", "Checked"}).describe("Toggled on the original layout receives Key and Checked.")
        .method("Add Progress Bar", [](StackReference& host) {
            return host.append<TypedControlReference<glw::ProgressBar>>("ProgressBar");
        })
        .method("Clear Dynamic Children", &StackReference::clear)
            .describe("Remove all children added by Logic. Keep controls placed in Designer.");
}
} // namespace flowgui::controls
