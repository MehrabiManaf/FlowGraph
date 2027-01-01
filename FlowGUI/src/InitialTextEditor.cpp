// SPDX-License-Identifier: GPL-3.0-only
#include "InitialTextEditor.hpp"
#include "Form.hpp"
#include <FlowGraphGLEditor/FontPicker.hpp>
#include <GLWidgets/Widgets/ColorPicker.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/ComboBox.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

namespace flowgui {
namespace {
using glw::tr;

class InitialTextEditor final : public glw::Widget {
public:
    explicit InitialTextEditor(const Control& control, const FormProject* project) {
        setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical, 8.f));
        setMinimumSize({400, 0});
        add(std::make_unique<glw::Label>(glw::Label::Props{
            .text = tr("Select text to format. With no selection, formatting applies to all text."),
            .muted = true, .wrap = true}));
        editor = &add(std::make_unique<glw::TextEdit>());
        editor->setFramed(true);
        editor->setLineNumbers(false);
        editor->setCurrentLineHighlighted(false);
        editor->setMinimumSize({0, 210});
        editor->setWrap(true);
        auto base = fontSpec(controlFont(control.properties));
        base.data = control.fontData;
        editor->setFontOverride(base);
        editor->setTextColorOverride(glw::colorFromHex(control.properties["textColor"].asString(), true));
        loadInitialText(*editor, control);
        if (project && !project->textStyles.empty()) {
            std::vector<glw::LocalizedText> names{tr("Text style")};
            std::vector<Control> styles;
            for (const auto& [name, style] : project->textStyles) {
                names.emplace_back(name);
                styles.push_back(style);
            }
            auto& picker = add(std::make_unique<glw::ComboBox>(glw::ComboBox::Props{.items = std::move(names)}));
            picker.setOnChanged([this, &picker, styles](std::size_t i) {
                if (!i || i > styles.size()) return;
                const auto& style = styles[i - 1];
                auto ink = propertyColor(style.properties["textColor"].asString(), *context());
                editor->formatBlocks(target(), [&](auto& run) {
                    setBlockFont(run, controlFont(style.properties), style.fontData);
                    run.foreground = ink;
                });
                picker.setCurrent(0);
                editor->focus();
            });
        }

        auto& bar = add(std::make_unique<glw::Widget>());
        bar.setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Horizontal, 5.f));
        const auto button = [&](glw::LocalizedText label, std::function<void()> action) {
            auto& tool = bar.add(std::make_unique<glw::Button>(label, std::move(action)));
            tool.label().setElide(true);
            tool.setToolTip(label);
            tool.setStretch(1);
        };
        button(tr("Font"), [this] { chooseFont(); });
        button(tr("Text color"), [this] { chooseColor(false); });
        button(tr("Background"), [this] { chooseColor(true); });
        button(tr("Clear formatting"), [this] {
            editor->formatBlocks(target(), [](auto& style) { style = {}; });
            editor->focus();
        });
    }

    glw::TextEdit* editor;

private:
    std::shared_ptr<int> lifetime_ = std::make_shared<int>();

    glw::TextRange target() const {
        if (editor->hasSelection()) return editor->selection();
        const auto last = editor->lineCount() - 1;
        return {{}, {last, editor->line(last).size()}};
    }

    void chooseColor(bool background) {
        const auto range = target();
        const auto style = editor->blockStyleAt(range.from);
        const auto& palette = context()->theme.palette;
        const auto color = background ? style.background.value_or(palette.selection) : style.foreground.value_or(palette.text);
        glw::showColorPicker(*this, color, [this, alive = std::weak_ptr<int>(lifetime_), range, background](glw::Color value) {
            if (alive.expired()) return;
            editor->formatBlocks(range, [=](auto& run) { (background ? run.background : run.foreground) = value; });
            editor->focus();
        }, true);
    }

    void chooseFont() {
        const auto range = target();
        const auto style = editor->blockStyleAt(range.from);
        const auto original = blockFont(style);
        fged::gl::showFontPicker(*this, original, [this, alive = std::weak_ptr<int>(lifetime_), range, original](const fg::Font& chosen) {
            if (alive.expired() || chosen == original) return;
            // Changing the size of a mixed selection must preserve its bold and italic runs.
            editor->formatBlocks(range, [&](auto& run) {
                auto font = blockFont(run);
                if (chosen.size != original.size) font.size = chosen.size;
                if (chosen.bold != original.bold) font.bold = chosen.bold;
                if (chosen.italic != original.italic) font.italic = chosen.italic;
                if (chosen.underline != original.underline) font.underline = chosen.underline;
                if (chosen.strikeout != original.strikeout) font.strikeout = chosen.strikeout;
                if (chosen.file != original.file || chosen.face != original.face) {
                    font.file = chosen.file;
                    font.face = chosen.face;
                }
                if (font != blockFont(run)) setBlockFont(run, font, run.face && run.face->file == font.file ? run.face->data : nullptr);
            });
            editor->focus();
        }, maximumControlFontSize, style.face ? style.face->data : nullptr);
    }
};
} // namespace

void showInitialTextEditor(glw::Widget& owner, const Control& control,
                           std::function<void(const glw::TextEdit&)> accepted, glw::TextRange selection, const FormProject* project) {
    auto content = std::make_unique<InitialTextEditor>(control, project);
    auto* editor = content->editor;
    const bool opened = glw::showDialog(owner, {.title = tr("Initial text"), .content = std::move(content),
        .buttons = {tr("Apply"), tr("Cancel")},
        .onClosed = [editor, accepted = std::move(accepted)](std::optional<std::size_t> button) {
            if (button == 0u) accepted(*editor);
        }});
    if (opened) editor->select(selection.from, selection.to);
}
} // namespace flowgui
