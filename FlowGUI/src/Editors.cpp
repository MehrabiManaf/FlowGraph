// SPDX-License-Identifier: GPL-3.0-only
#include "ControlSupport.hpp"
#include <FlowGraph/SharedTypes/Geometry.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/LineEdit.hpp>
#include <GLWidgets/Widgets/SpinBox.hpp>
#include <GLWidgets/Widgets/ColorPicker.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>

namespace flowgui::controls {
std::optional<glw::Color> parseColor(std::string_view text) {
    if (text.empty()) return {};
    if (auto color = glw::colorFromHex(text, true)) return color;
    throw fg::ScriptError("Use #RRGGBB or #RRGGBBAA.");
}

std::string rgbText(const glw::Color& color) { return glw::colorHex(color, color.a < 1.f); }

namespace {
using Int = std::int64_t;
using Parts = std::array<Int, 3>;

int monthDays(Int year, Int month) {
    using namespace std::chrono;
    return static_cast<int>(unsigned((std::chrono::year{int(year)} / std::chrono::month{unsigned(month)} / last).day()));
}

void inlineField(glw::LineEdit& field, const glw::UiContext& ui, float width) {
    auto style = ui.theme.lineEdit;
    style.background = {.normal = {0, 0, 0, 0}, .hovered = ui.theme.palette.hover, .focused = ui.theme.palette.surface};
    style.bevel = {};
    style.borderWidth = 0;
    style.focusRing = {0, 0, 0, 0};
    style.focusLineWidth = 2;
    style.cornerRadius = 4;
    style.padding = {5, 3, 5, 3};
    style.width = width;
    field.setStyle(style);
}

void frame(glw::PaintContext& context, glw::Size size) {
    const auto& p = context.ui.theme.palette;
    const glw::Rect area{0.5f, 0.5f, size.width - 1, size.height - 1};
    context.painter.fillRoundedRect(area, 6, p.base);
    context.painter.strokeRoundedRect(area, 6, 1, p.border);
}

template<bool Date>
class TemporalEdit final : public glw::Widget {
public:
    TemporalEdit(const ControlSettings& props, FormEvent fire) : fire_(std::move(fire)) {
        setAlignment(glw::Alignment::Stretch, glw::Alignment::Center);
        setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Horizontal, 2.0f));
        setPadding({35, 4, 5, 4});
        setEnabled(props["enabled"].asBool());
        setToolTip(glw::LocalizedText(props["tooltip"].asString()));
        constexpr auto names = Date ? std::array{"year", "month", "day"} : std::array{"hour", "minute", "second"};
        constexpr auto limits = Date ? Parts{9999, 12, 31} : Parts{23, 59, 59};
        for (size_t i = 0; i < 3; ++i) {
            if (i) {
                auto& separator = add(std::make_unique<glw::Label>(glw::Label::Props{
                    .text = glw::LocalizedText(Date ? "/" : ":"), .muted = true}));
                separator.setAlignment(glw::Alignment::Center, glw::Alignment::Center);
            }
            auto field = std::make_unique<glw::SpinBox>(glw::SpinBox::Props{
                .value = double(props[names[i]].asInt()), .minimum = Date ? 1.0 : 0.0, .maximum = double(limits[i]),
                .onChanged = [this, i](double) {
                    if constexpr (Date) if (i < 2) updateDays();
                    const auto p = parts();
                    emit(fire_, Date ? "Date Changed" : "Time Changed", {p[0], p[1], p[2]});
                }, .buttons = false, .minimumDigits = Date && i == 0 ? 4 : 2});
            field->setToolTip(glw::tr(Date ? (i == 0 ? "Year" : i == 1 ? "Month" : "Day") :
                                             (i == 0 ? "Hour" : i == 1 ? "Minute" : "Second")));
            field->setFixedWidth(Date && i == 0 ? 56.0f : 36.0f);
            fields_[i] = &add(std::move(field));
            if constexpr (!Date) {
                if (i == 2 && !props["seconds"].asBool()) {
                    children()[3]->setVisible(false);
                    fields_[i]->setVisible(false);
                }
            }
        }
        if constexpr (Date) updateDays();
    }
    Parts parts() const {
        return {Int(fields_[0]->value()), Int(fields_[1]->value()), Int(fields_[2]->value())};
    }
    void set(Parts parts) {
        fields_[0]->setValue(double(parts[0]));
        fields_[1]->setValue(double(parts[1]));
        if constexpr (Date) updateDays();
        fields_[2]->setValue(double(parts[2]));
    }
private:
    void onStyleChanged() override {
        if (const auto* ui = context())
            for (auto* field : fields_) inlineField(field->field(), *ui, 32);
    }
    void onRootChanged() override { onStyleChanged(); }
    void paint(glw::PaintContext& context) override {
        frame(context, size());
        auto& p = context.painter;
        const auto& colors = context.ui.theme.palette;
        const float x = rightToLeft() ? size().width - 18 : 18, y = size().height / 2;
        if constexpr (Date) {
            p.strokeRoundedRect({x - 8, y - 6, 16, 14}, 2, 1.5f, colors.mutedText);
            p.drawLine({x - 8, y - 2}, {x + 8, y - 2}, 1.4f, colors.mutedText);
            for (float delta : {-4.0f, 4.0f}) p.drawLine({x + delta, y - 8}, {x + delta, y - 4}, 2, colors.accent);
            p.fillRoundedRect({x - 4, y + 1, 4, 4}, 1, colors.accent);
        } else {
            p.strokeRoundedRect({x - 8, y - 8, 16, 16}, 8, 1.5f, colors.mutedText);
            p.drawLine({x, y}, {x, y - 5}, 1.6f, colors.mutedText);
            p.drawLine({x, y}, {x + 4, y + 2}, 1.8f, colors.accent);
        }
    }
    void updateDays() { fields_[2]->setRange(1, monthDays(parts()[0], parts()[1])); }
    FormEvent fire_;
    std::array<glw::SpinBox*, 3> fields_{};
};

template<bool Date>
ControlType temporalType() {
    using Edit = TemporalEdit<Date>;
    const char* target = Date ? "FormDateEdit" : "FormTimeEdit";
    using Fields = std::vector<ControlType::Property>;
    const auto names = Date ? std::vector<std::string>{"Year", "Month", "Day"} : std::vector<std::string>{"Hour", "Minute", "Second"};
    auto props = Date ? Fields{{"year", "Year", 2026, {}, 1, 9999}, {"month", "Month", 1, {}, 1, 12}, {"day", "Day", 1, {}, 1, 31}} :
        Fields{{"hour", "Hour", 0, {}, 0, 23}, {"minute", "Minute", 0, {}, 0, 59}, {"second", "Second", 0, {}, 0, 59}};
    if constexpr (!Date) props.push_back({"seconds", "Show seconds", true});
    props.push_back({"enabled", "Enabled", true});
    props.push_back({"tooltip", "Tooltip", ""});
    return {.type = Date ? "DateEdit" : "TimeEdit",
        .events = {{Date ? "Date Changed" : "Time Changed", {{names[0], "int"}, {names[1], "int"}, {names[2], "int"}}}},
        .create = [](const FormItem& item, FormEvent fire) { return std::make_unique<Edit>(ControlSettings(item), std::move(fire)); },
        .operations = [target, names](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<Edit> cmd{reg, id, widget, dispatch, target};
            cmd.validated(Date ? "Set Date" : "Set Time", names, +[](Int a, Int b, Int c) {
                if constexpr (Date) {
                    if (a < 1 || a > 9999 || b < 1 || b > 12 || c < 1 || c > monthDays(a, b)) throw fg::ScriptError("Invalid calendar date.");
                } else if (a < 0 || a > 23 || b < 0 || b > 59 || c < 0 || c > 59) throw fg::ScriptError("Invalid time.");
                return Parts{a, b, c};
            }, +[](Edit& edit, Parts parts) { edit.set(parts); });
            cmd.read(Date ? "Get Year" : "Get Hour", {}, +[](const Edit& edit) { return edit.parts()[0]; });
            cmd.read(Date ? "Get Month" : "Get Minute", {}, +[](const Edit& edit) { return edit.parts()[1]; });
            cmd.read(Date ? "Get Day" : "Get Second", {}, +[](const Edit& edit) { return edit.parts()[2]; });
            cmd.add("Set Enabled", {"Enabled"}, +[](Edit& edit, bool enabled) { edit.setEnabled(enabled); });
        },
        .properties = std::move(props), .targetType = target, .targetLabel = Date ? "Date Edit" : "Time Edit",
        .target = makeTarget<TypedControlReference<Edit>>};
}

}

ControlType dateEditType() { return temporalType<true>(); }
ControlType timeEditType() { return temporalType<false>(); }

ControlType colorPickerType() {
    using View = glw::ColorPicker;
    return {.type = "ColorPicker", .events = {{"Color Changed", {{"Color", "Color"}}}},
        .create = [](const FormItem& item, FormEvent fire) {
            const ControlSettings settings(item);
            auto picker = std::make_unique<View>(View::Props{
                .color = parseColor(settings["color"].asString()).value_or(glw::Color{}),
                .alpha = true,
                .showHex = settings["showHex"].asBool(),
                .onChanged = [fire](glw::Color color) { emit(fire, "Color Changed", {rgbText(color)}); }
            });
            picker->setEnabled(settings["enabled"].asBool());
            picker->setToolTip(glw::LocalizedText(settings["tooltip"].asString()));
            return picker;
        },
        .operations = [](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            Commands<View> cmd{reg, id, widget, dispatch, "FormColorPicker"};
            cmd.validated("Set Color", {"Color"}, +[](fg::Color color) {
                return *parseColor(color.text());
            }, +[](View& picker, glw::Color color) { picker.setColor(color); });
            cmd.read("Get Color", {}, +[](const View& picker) { return fg::Color::parse(rgbText(picker.color())); });
            cmd.add("Set Enabled", {"Enabled"}, +[](View& picker, bool enabled) { picker.setEnabled(enabled); });
        },
        .properties = {{"color", "Color", "#4080D0"}, {"showHex", "Show hex code", true}, {"enabled", "Enabled", true}, {"tooltip", "Tooltip", ""}},
        .targetType = "FormColorPicker", .targetLabel = "Color Picker", .target = makeTarget<TypedControlReference<View>>};
}

int dateEditDayLimit(const FormItem& item) {
    const ControlSettings props(item);
    return monthDays(props["year"].asInt(), props["month"].asInt());
}
} // namespace flowgui::controls
