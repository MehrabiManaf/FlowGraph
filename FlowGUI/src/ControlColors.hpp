// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ControlSupport.hpp"
#include <FlowGraph/SharedTypes/Geometry.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <charconv>

namespace flowgui::controls {
using ColorInput = std::shared_ptr<const fg::Color>;
inline std::string colorText(const ColorInput& color) { return color ? color->text() : std::string{}; }

constexpr std::string_view themeColorPrefix = "theme:";

struct ChartColor {
    std::optional<glw::Color> fixed;
    std::optional<std::size_t> themeIndex;
};

inline ChartColor parseChartColor(std::string_view text) {
    if (!text.starts_with(themeColorPrefix)) return {.fixed = parseColor(text)};
    text.remove_prefix(themeColorPrefix.size());
    std::size_t index = 0;
    const auto last = text.data() + text.size();
    const auto [end, error] = std::from_chars(text.data(), last, index);
    if (error != std::errc{} || end != last) throw fg::ScriptError("Use a theme color in the form theme:0.");
    return {.themeIndex = index};
}

void setControlTextColor(glw::Widget& widget, ChartColor color);
void setControlFontSize(glw::Widget& widget, double size);

inline const FormBindings::ChartPalette& defaultChartPalette() {
    static const auto palette = glw::Theme::dark().chart.series;
    return palette;
}

inline std::optional<glw::Color> resolveColor(const ChartColor& color, const glw::UiContext* ui) {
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

} // namespace flowgui::controls
