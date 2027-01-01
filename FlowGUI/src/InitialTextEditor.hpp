// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "InitialText.hpp"

namespace flowgui {
struct Control;
void showInitialTextEditor(glw::Widget& owner, const Control& control,
                           std::function<void(const glw::TextEdit&)> accepted, glw::TextRange selection = {},
                           const FormProject* project = nullptr);
} // namespace flowgui
