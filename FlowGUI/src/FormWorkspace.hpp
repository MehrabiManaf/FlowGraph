// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace glw { class Application; class DockArea; class Window; class Widget; }
namespace fged::gl { class Studio; }

namespace flowgui {
struct Form;

struct FormWorkspaceOptions {
    std::function<void(const std::string&)> onProjectPath;
    std::function<void()> onProjectBrowserRequested;
    std::function<void(glw::Widget&)> onExtensionsRequested;
    std::function<bool(const std::string&, std::function<void(std::string)>)> onOpenFailed;
    std::function<void()> onTutorialRequested;
    std::function<void(glw::Widget&)> onTutorialSamplesRequested;
    std::function<void()> onDocumentReplacing;
    std::function<std::unique_ptr<glw::Widget>(std::unique_ptr<glw::Widget>)> wrapTutorialWorkspace;
    std::string initialExtensionError;
};

class FormWorkspace {
public:
    FormWorkspace(glw::Application& app, const std::string& path, std::string plugins, FormWorkspaceOptions options = {});
    ~FormWorkspace();
    FormWorkspace(const FormWorkspace&) = delete;
    FormWorkspace& operator=(const FormWorkspace&) = delete;

    glw::Window& window() const;
    fged::gl::Studio& logic() const;
    const Form& form() const;
    glw::DockArea* tutorialArea(bool designer, bool reveal, std::string_view panel = {});
    void whenReadyToLeave(std::function<void()> then);

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}
