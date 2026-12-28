// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace glw { class Application; class Widget; }
namespace fged::gl { class Studio; }
namespace flowstudio {
void showExtensions(glw::Application& app, glw::Widget& owner, fged::gl::Studio* project = nullptr);
}
