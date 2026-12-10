// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <functional>
#include <memory>
#include <string>

namespace glw { class Application; class Window; }
namespace fged::gl { class Studio; }

namespace flowgui {

struct FormWorkspaceOptions {
    std::function<void(const std::string&)> onProjectPath;
    std::function<void()> onProjectBrowserRequested;
};

class FormWorkspace {
public:
    FormWorkspace(glw::Application& app, const std::string& path, std::string plugins, FormWorkspaceOptions options = {});
    ~FormWorkspace();
    FormWorkspace(const FormWorkspace&) = delete;
    FormWorkspace& operator=(const FormWorkspace&) = delete;

    glw::Window& window() const;
    fged::gl::Studio& logic() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}
