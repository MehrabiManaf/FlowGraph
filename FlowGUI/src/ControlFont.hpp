// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Form.hpp"
#include <FlowGraph/Json.hpp>
#include <FlowGraph/SharedTypes/Font.hpp>
#include <GLWidgets/Text/Font.hpp>
#include <algorithm>

namespace flowgui {
inline const Control& projectTextStyle(const std::string& name) {
    static const Control inherited;
    if (name.empty()) return inherited;
    auto* instance = fg::currentInstance();
    const auto* form = instance ? static_cast<const FormBindings*>(instance->userData()) : nullptr;
    if (form && form->project) {
        const auto& styles = form->project->textStyles;
        if (auto it = styles.find(name); it != styles.end()) return it->second;
    }
    throw fg::ScriptError("Unknown project text style: " + name);
}

inline constexpr double maximumControlFontSize = 96;

inline bool isFontProperty(std::string_view key) {
    return key == "fontSize" || key == "bold" || key == "italic" || key == "underline" ||
           key == "strikeout" || key == "fontFile" || key == "fontFace";
}

inline fg::Font controlFont(const fg::Json& properties) {
    return {std::clamp(properties["fontSize"].asFloat(), 0., maximumControlFontSize),
            properties["bold"].asBool(), properties["italic"].asBool(), properties["underline"].asBool(),
            properties["strikeout"].asBool(), properties["fontFile"].asString(),
            std::clamp<std::int64_t>(properties["fontFace"].asInt(), 0, 65535)};
}

inline void storeControlFont(fg::Json& properties, const fg::Font& font) {
    std::erase_if(properties.members(), [](const auto& member) { return isFontProperty(member.first); });
    if (font.size) properties.set("fontSize", font.size);
    if (font.bold) properties.set("bold", true);
    if (font.italic) properties.set("italic", true);
    if (font.underline) properties.set("underline", true);
    if (font.strikeout) properties.set("strikeout", true);
    if (!font.file.empty()) properties.set("fontFile", font.file);
    if (font.face) properties.set("fontFace", font.face);
}

inline glw::text::FontSpec fontSpec(const fg::Font& font) {
    return {static_cast<float>(font.size), font.bold, font.italic, font.underline, font.strikeout,
            font.file, static_cast<int>(font.face)};
}
} // namespace flowgui
