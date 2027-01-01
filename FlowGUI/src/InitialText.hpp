// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ControlFont.hpp"
#include <GLWidgets/Widgets/TextEdit.hpp>

namespace flowgui {
struct Control;
void loadInitialText(glw::TextEdit& editor, const Control& control);
void storeInitialText(Control& control, const glw::TextEdit& editor);
// The same document is used by Details, the form preview and the running control.
void applyInitialTextPlacement(glw::TextEdit& editor, const fg::Json& properties);
void loadInitialText(glw::TextEdit& editor, const fg::Json& properties);
void storeInitialText(fg::Json& properties, const glw::TextEdit& editor);
fg::Font blockFont(const glw::TextBlockStyle& style);
void setBlockFont(glw::TextBlockStyle& style, const fg::Font& font, std::shared_ptr<const std::string> data = {});
} // namespace flowgui
