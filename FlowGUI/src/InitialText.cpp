// SPDX-License-Identifier: GPL-3.0-only
#include "InitialText.hpp"
#include "ControlText.hpp"
#include "Form.hpp"
#include "Utf8.hpp"
#include <GLWidgets/Widgets/ColorPicker.hpp>

namespace flowgui {
namespace {
// Walk the sorted boundaries once. Files and Logic use Unicode code points,
// while TextEdit addresses UTF-8 bytes within logical lines.
struct Cursor {
    std::string_view text;
    std::size_t byte = 0;
    std::int64_t index = 0;
    glw::TextPosition position;

    void next() {
        if (text[byte] == '\r' || text[byte] == '\n') {
            if (text[byte++] == '\r' && byte < text.size() && text[byte] == '\n') ++byte;
            position = {position.line + 1, 0};
        } else {
            const auto end = fg::utf8::next(text, byte);
            position.column += end - byte;
            byte = end;
        }
        ++index;
    }

    glw::TextPosition positionAt(std::int64_t end) {
        while (index < end && byte < text.size()) next();
        return position;
    }

    std::int64_t indexAt(glw::TextPosition end) {
        while (position < end && byte < text.size()) next();
        return index;
    }
};
} // namespace

fg::Font blockFont(const glw::TextBlockStyle& style) {
    fg::Font font{style.size, false, false, style.underline, style.strikeout};
    if (style.face) {
        font.bold = style.face->bold;
        font.italic = style.face->italic;
        font.file = style.face->file;
        font.face = style.face->face;
    }
    return font;
}

void setBlockFont(glw::TextBlockStyle& style, const fg::Font& font, std::shared_ptr<const std::string> data) {
    style.size = static_cast<float>(font.size);
    style.underline = font.underline;
    style.strikeout = font.strikeout;
    style.font = nullptr;
    style.face.reset();
    if (data || font.bold || font.italic || !font.file.empty()) {
        auto spec = fontSpec(font);
        spec.data = std::move(data);
        spec.size = 0;
        spec.underline = spec.strikeout = false;
        style.face = std::make_shared<const glw::text::FontSpec>(std::move(spec));
    }
}

void applyInitialTextPlacement(glw::TextEdit& editor, const fg::Json& properties) {
    controls::configureTextPlacement(editor, properties);
    editor.setLineSpacing(controls::lineSpacing(properties["lineSpacing"].asFloat(1)));
}

static void loadDocument(glw::TextEdit& editor, const fg::Json& properties, const Control* control) {
    applyInitialTextPlacement(editor, properties);
    const auto& text = properties["text"].asString();
    Cursor cursor{text};
    std::vector<glw::TextEdit::Block> blocks;
    const auto& entries = properties["textStyles"].items();
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto& entry = entries[i];
        const auto start = entry["start"].asInt(-1), length = entry["length"].asInt();
        if (start < cursor.index || length <= 0 || start > static_cast<std::int64_t>(text.size())) continue;
        const auto from = cursor.positionAt(start);
        if (cursor.byte == text.size()) break;
        const auto to = cursor.positionAt(start + std::min(length, static_cast<std::int64_t>(text.size()) - start));
        glw::TextBlockStyle style;
        style.foreground = glw::colorFromHex(entry["foreground"].asString(), true);
        style.background = glw::colorFromHex(entry["background"].asString(), true);
        setBlockFont(style, controlFont(entry), control && control->rangeFonts.contains(i) ? control->rangeFonts.at(i) : nullptr);
        blocks.push_back({{from, to}, std::move(style)});
    }
    editor.setStyledText(text, std::move(blocks));
}

void loadInitialText(glw::TextEdit& editor, const fg::Json& properties) { loadDocument(editor, properties, nullptr); }
void loadInitialText(glw::TextEdit& editor, const Control& control) { loadDocument(editor, control.properties, &control); }

void storeInitialText(Control& control, const glw::TextEdit& editor) {
    storeInitialText(control.properties, editor);
    control.rangeFonts.clear();
    std::size_t index = 0;
    for (const auto& block : editor.styledBlocks()) {
        if (block.style.face && block.style.face->data) control.rangeFonts[index] = block.style.face->data;
        ++index;
    }
}

void storeInitialText(fg::Json& properties, const glw::TextEdit& editor) {
    properties.set("text", editor.text());
    if (editor.styledBlocks().empty()) {
        std::erase_if(properties.members(), [](const auto& entry) { return entry.first == "textStyles"; });
        return;
    }
    auto entries = fg::Json::array();
    Cursor cursor{properties["text"].asString()};
    for (const auto& [range, style] : editor.styledBlocks()) {
        const auto start = cursor.indexAt(range.from);
        const auto end = cursor.indexAt(range.to);
        auto entry = fg::Json::object();
        entry.set("start", start);
        entry.set("length", end - start);
        if (style.foreground) entry.set("foreground", glw::colorHex(*style.foreground, true));
        if (style.background) entry.set("background", glw::colorHex(*style.background, true));
        storeControlFont(entry, blockFont(style));
        entries.push(std::move(entry));
    }
    properties.set("textStyles", std::move(entries));
}
} // namespace flowgui
