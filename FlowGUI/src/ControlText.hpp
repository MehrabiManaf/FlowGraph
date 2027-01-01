// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ControlSupport.hpp"
#include <GLWidgets/Text/TextLayout.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>

namespace flowgui::controls {
enum class ReadingDirection { Default, Auto, LeftToRight, RightToLeft };
enum class VerticalTextPlacement { Keep, Top, Center, Bottom };
enum class TextOverflow { Clip, Ellipsis, Wrap };

inline TextOverflow textOverflow(const fg::Json& properties) {
    if (properties["textOverflow"].isNull()) {
        if (properties["wrap"].asBool()) return TextOverflow::Wrap;
        if (properties["elide"].asBool()) return TextOverflow::Ellipsis;
    }
    switch (properties["textOverflow"].asInt()) {
    case 1: return TextOverflow::Ellipsis;
    case 2: return TextOverflow::Wrap;
    default: return TextOverflow::Clip;
    }
}

inline constexpr double minLineSpacing = .8, maxLineSpacing = 4;
inline constexpr double minLetterSpacing = -4, maxLetterSpacing = 32;

inline float letterSpacing(double spacing) {
    return std::isfinite(spacing) ? static_cast<float>(std::clamp(spacing, minLetterSpacing, maxLetterSpacing)) : 0.f;
}

inline float lineSpacing(double multiplier) {
    return std::isfinite(multiplier) ? static_cast<float>(std::clamp(multiplier, minLineSpacing, maxLineSpacing)) : 1.f;
}

template<class Widget, class Target, class Access = std::identity>
void addLineSpacing(Commands<Widget, Target>& commands, Access = {}) {
    if (!commands.methods) return;
    commands.add("Set Line Spacing", {"Multiplier"}, +[](Widget& widget, double multiplier) {
        Access{}(widget).setLineSpacing(lineSpacing(multiplier));
    });
    commands.methods->describe("Scale each line's natural height from 0.8 to 4. Use 1 for normal spacing.");
    commands.registry.mutableFunction(commands.methods->type()->name + ".Set Line Spacing")->withDefault(0, 1.0);
}

inline std::optional<glw::text::TextDirection> paragraphDirection(ReadingDirection direction) {
    using D = glw::text::TextDirection;
    switch (direction) {
    case ReadingDirection::Auto: return D::Auto;
    case ReadingDirection::LeftToRight: return D::LeftToRight;
    case ReadingDirection::RightToLeft: return D::RightToLeft;
    default: return {};
    }
}

inline void configureTextPlacement(auto& view, const fg::Json& properties, int defaultAlignment = 0) {
    using A = glw::text::TextAlignment;
    using V = glw::text::VerticalAlignment;
    view.setLetterSpacing(letterSpacing(properties["letterSpacing"].asFloat()));
    // Keep the original Label indices independent of GLWidgets' enum order.
    constexpr A choices[]{A::Start, A::Center, A::End, A::Left, A::Right};
    const auto index = properties["textAlignment"].asInt(defaultAlignment);
    view.setTextAlignment(choices[index >= 0 && index < 5 ? index : defaultAlignment]);
    const auto vertical = properties["verticalTextAlignment"].asInt(-1);
    if (vertical >= 0 && vertical <= 2) view.setVerticalTextAlignment(static_cast<V>(vertical));
    const auto direction = properties["textDirection"].asInt();
    view.setTextDirection(paragraphDirection(direction >= 0 && direction <= 3 ?
        static_cast<ReadingDirection>(direction) : ReadingDirection::Default));
}

template<class Widget, class Target, class Access = std::identity>
void addTextPlacement(Commands<Widget, Target>& commands, Access = {}) {
    if (!commands.methods) return;
    commands.add("Set Text Alignment", {"Alignment", "Vertical"}, +[](Widget& widget, glw::text::TextAlignment value,
                                                                     VerticalTextPlacement vertical) {
        auto& view = Access{}(widget);
        view.setTextAlignment(value);
        using V = glw::text::VerticalAlignment;
        switch (vertical) {
        case VerticalTextPlacement::Top: view.setVerticalTextAlignment(V::Top); break;
        case VerticalTextPlacement::Center: view.setVerticalTextAlignment(V::Center); break;
        case VerticalTextPlacement::Bottom: view.setVerticalTextAlignment(V::Bottom); break;
        case VerticalTextPlacement::Keep: break;
        }
    });
    commands.methods->describe("Start and End follow the reading direction. Vertical defaults to keeping the current alignment.");
    commands.add("Set Text Direction", {"Direction"}, +[](Widget& widget, ReadingDirection value) {
        Access{}(widget).setTextDirection(paragraphDirection(value));
    });
    commands.methods->describe("Auto uses the first strong character of each paragraph. Default restores the control's original behavior.");
    commands.add("Set Letter Spacing", {"Spacing"}, +[](Widget& widget, double spacing) {
        Access{}(widget).setLetterSpacing(letterSpacing(spacing));
    });
    commands.methods->describe("Adjust the gap between letters in device-independent pixels. Zero restores normal spacing. Joined letters stay connected.");
}
} // namespace flowgui::controls
