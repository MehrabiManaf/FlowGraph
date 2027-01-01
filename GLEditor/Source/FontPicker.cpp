// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: GPL-3.0-only
#include <FlowGraphGLEditor/FontPicker.hpp>
#include <GLWidgets/Text/Font.hpp>
#include <GLWidgets/Widgets/CheckBox.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/SpinBox.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/LineEdit.hpp>
#include <algorithm>
#include <memory>
#include <utility>

namespace fged::gl {
using glw::tr;

void showFontPicker(glw::Widget& owner, fg::Font initial, std::function<void(const fg::Font&)> done,
                    double maximumSize, std::shared_ptr<const std::string> embedded) {
    auto font = std::make_shared<fg::Font>(std::move(initial));
    auto form = std::make_unique<glw::Widget>();
    form->setMinimumSize({350, 0});
    form->setLayout(std::make_unique<glw::GridLayout>(std::vector<glw::GridColumn>{{}, {.stretch = 1}}, 10.f, 6.f));
    auto example = std::make_unique<glw::Label>(glw::Label::Props{.text = "Aa Bb 123", .elide = true});
    example->setMinimumSize({180, 52});
    const auto update = [font, sample = example.get(), embedded, name = font->file] {
        sample->setFontOverride({static_cast<float>(std::min(font->size, 32.)), font->bold, font->italic,
                                 font->underline, font->strikeout, font->file, static_cast<int>(font->face),
                                 font->file == name ? embedded : nullptr});
    };
    update();
    const auto label = [&](glw::LocalizedText text) { form->add(std::make_unique<glw::Label>(std::move(text))); };
    label(tr("Preview"));
    form->add(std::move(example));
    label(tr("Font size"));
    form->add(std::make_unique<glw::SpinBox>(glw::SpinBox::Props{.value = font->size, .minimum = 0,
        .maximum = maximumSize, .decimals = -1, .onChanged = [font, update](double v) { font->size = v; update(); }}));
    const auto toggle = [&](glw::LocalizedText title, bool fg::Font::*flag) {
        form->add(std::make_unique<glw::CheckBox>(glw::CheckBox::Props{.text = std::move(title), .checked = (*font).*flag,
            .onToggled = [font, flag, update](bool on) { (*font).*flag = on; update(); }}));
    };
    toggle(tr("Bold"), &fg::Font::bold);
    toggle(tr("Italic"), &fg::Font::italic);
    toggle(tr("Underline"), &fg::Font::underline);
    toggle(tr("Strikeout"), &fg::Font::strikeout);
    label(tr("Font file"));
    form->add(std::make_unique<glw::LineEdit>(glw::LineEdit::Props{.text = font->file,
        .onChanged = [font, update](const std::string& path) { font->file = path; update(); }}));
    label(tr("Face"));
    form->add(std::make_unique<glw::SpinBox>(glw::SpinBox::Props{.value = double(font->face), .minimum = 0,
        .maximum = 65535, .onChanged = [font, update](double v) { font->face = static_cast<std::int64_t>(v); update(); }}));
    glw::showDialog(owner, {.title = tr("Font"), .content = std::move(form), .buttons = {tr("OK"), tr("Cancel")},
        .onClosed = [font, done = std::move(done)](std::optional<std::size_t> button) {
            if (button == 0u) done(*font);
        }});
}

} // namespace fged::gl
