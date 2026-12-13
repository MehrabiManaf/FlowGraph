// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: GPL-3.0-only
#include "NodeTexts.hpp"

namespace fged::gl {

namespace {
fg::Translations& texts() {
    static fg::Translations t;
    return t;
}
} // namespace

const fg::Translations& nodeTexts() {
    return texts();
}

// The path of a category of the palette, as menus show it: "Math|Float" as "Math › Float".
std::string categoryShown(const std::string& path) {
    std::string out = nodeTexts().category(path);
    for (std::size_t at = out.find('|'); at != std::string::npos; at = out.find('|', at))
        out.replace(at, 1, " \xE2\x80\xBA ");
    return out;
}

fg::Translations& editableNodeTexts() {
    return texts();
}

std::string enumValueText(const fg::TypeDesc* type, int64_t value) {
    if (!type)
        return std::to_string(value);
    const std::string name = type->enumName(value);
    return type->hasEnumValue(value) ? nodeTexts().enumValue(type->name, name) : name;
}

} // namespace fged::gl
