// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Form.hpp"
#include <array>

namespace flowgui {
template<class T>
struct FormChoice { T value; const char* key; const char* label; };

inline constexpr std::array formColors{
    FormChoice<std::optional<glw::ColorScheme>>{std::nullopt, "inherit", "Inherit"},
    FormChoice<std::optional<glw::ColorScheme>>{glw::ColorScheme::Dark, "dark", "Dark"},
    FormChoice<std::optional<glw::ColorScheme>>{glw::ColorScheme::Light, "light", "Light"},
    FormChoice<std::optional<glw::ColorScheme>>{glw::ColorScheme::Dusk, "dusk", "Dusk"},
    FormChoice<std::optional<glw::ColorScheme>>{glw::ColorScheme::Sand, "sand", "Sand"},
    FormChoice<std::optional<glw::ColorScheme>>{glw::ColorScheme::Turquoise, "turquoise", "Turquoise"},
    FormChoice<std::optional<glw::ColorScheme>>{glw::ColorScheme::Celadon, "celadon", "Celadon"},
    FormChoice<std::optional<glw::ColorScheme>>{glw::ColorScheme::Midnight, "midnight", "Midnight"}
};
inline constexpr std::array formStyles{
    FormChoice<std::optional<glw::ThemeStyle>>{std::nullopt, "inherit", "Inherit"},
    FormChoice<std::optional<glw::ThemeStyle>>{glw::ThemeStyle::Studio, "studio", "Studio"},
    FormChoice<std::optional<glw::ThemeStyle>>{glw::ThemeStyle::Fluid, "fluid", "Fluid"},
    FormChoice<std::optional<glw::ThemeStyle>>{glw::ThemeStyle::Plain, "plain", "Plain"},
    FormChoice<std::optional<glw::ThemeStyle>>{glw::ThemeStyle::Plastic, "plastic", "Plastic"},
    FormChoice<std::optional<glw::ThemeStyle>>{glw::ThemeStyle::Metal, "metal", "Metal"},
    FormChoice<std::optional<glw::ThemeStyle>>{glw::ThemeStyle::Solid, "solid", "Solid"},
    FormChoice<std::optional<glw::ThemeStyle>>{glw::ThemeStyle::Glass, "glass", "Glass"}
};
inline constexpr std::array layoutChoices{
    FormChoice{LayoutKind::Grid, "grid", "Grid"},
    FormChoice{LayoutKind::Horizontal, "horizontal", "Horizontal"},
    FormChoice{LayoutKind::Vertical, "vertical", "Vertical"},
    FormChoice{LayoutKind::Overlay, "overlay", "Overlay"}
};
inline constexpr std::array pageLayouts{
    FormChoice{LayoutKind::Tabs, "tabs", "Tab View"},
    FormChoice{LayoutKind::Splitter, "splitter", "Splitter"}
};
inline constexpr std::array dockSides{
    FormChoice{glw::DockSide::End, "end", "End"},
    FormChoice{glw::DockSide::Start, "start", "Start"},
    FormChoice{glw::DockSide::Top, "top", "Top"},
    FormChoice{glw::DockSide::Bottom, "bottom", "Bottom"}
};
inline constexpr std::array scrollPolicies{
    FormChoice{glw::ScrollBarPolicy::Auto, "auto", "As needed"},
    FormChoice{glw::ScrollBarPolicy::Always, "always", "Always"},
    FormChoice{glw::ScrollBarPolicy::Never, "never", "Never"}
};
inline constexpr std::array alignmentChoices{
    FormChoice<std::optional<glw::Alignment>>{std::nullopt, "automatic", "Automatic"},
    FormChoice<std::optional<glw::Alignment>>{glw::Alignment::Stretch, "stretch", "Stretch"},
    FormChoice<std::optional<glw::Alignment>>{glw::Alignment::Start, "start", "Start"},
    FormChoice<std::optional<glw::Alignment>>{glw::Alignment::Center, "center", "Center"},
    FormChoice<std::optional<glw::Alignment>>{glw::Alignment::End, "end", "End"}
};
inline constexpr std::array stackAlignments{
    FormChoice{glw::Alignment::Start, "start", "Start"},
    FormChoice{glw::Alignment::Center, "center", "Center"},
    FormChoice{glw::Alignment::End, "end", "End"}
};
inline constexpr std::array sizeChoices{
    FormChoice{glw::SizePolicy::Automatic, "automatic", "Automatic"},
    FormChoice{glw::SizePolicy::Fixed, "fixed", "Fixed"},
    FormChoice{glw::SizePolicy::Minimum, "minimum", "Minimum"},
    FormChoice{glw::SizePolicy::Maximum, "maximum", "Maximum"},
    FormChoice{glw::SizePolicy::Preferred, "preferred", "Preferred"},
    FormChoice{glw::SizePolicy::Expanding, "expanding", "Expanding"},
    FormChoice{glw::SizePolicy::MinimumExpanding, "minimum-expanding", "Minimum Expanding"},
    FormChoice{glw::SizePolicy::Ignored, "ignored", "Ignored"}
};
}
