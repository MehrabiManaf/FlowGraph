// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <FlowGraph/SharedTypes/Font.hpp>
#include <functional>
#include <memory>

namespace glw { class Widget; }

namespace fged::gl {
// The callback runs only when the user confirms the preview.
void showFontPicker(glw::Widget& owner, fg::Font initial, std::function<void(const fg::Font&)> done,
                    double maximumSize = 4096, std::shared_ptr<const std::string> embedded = {});
}
