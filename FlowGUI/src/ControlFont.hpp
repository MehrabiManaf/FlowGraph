// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <FlowGraph/SharedTypes/Font.hpp>
#include <GLWidgets/Text/Font.hpp>

namespace flowgui {
inline glw::text::FontSpec fontSpec(const fg::Font& font) {
    return {static_cast<float>(font.size), font.bold, font.italic, font.underline, font.strikeout,
            font.file, static_cast<int>(font.face)};
}
} // namespace flowgui
