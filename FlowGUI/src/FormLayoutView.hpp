// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Form.hpp"

namespace flowgui {
using ItemView = std::function<std::unique_ptr<glw::Widget>(const FormItem&)>;
void buildLayout(glw::Widget& owner, const FormLayout& layout, const ItemView& create);
}
