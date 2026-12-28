// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <GLWidgets/Widgets/Settings.hpp>
#include <functional>
#include <memory>
#include <string>

namespace glw { class Application; class Widget; class Window; }

namespace flowstudio {

enum class ProjectType { Script, Form };
ProjectType projectType(const std::string& path);

class ProjectBrowser {
public:
    // False keeps the browser open while the host handles a recoverable error.
    using OpenProject = std::function<bool(ProjectType, const std::string&, bool introduction)>;

    ProjectBrowser(glw::Application& app, bool formsAvailable);
    glw::Window& show(OpenProject openProject, std::function<void(glw::Widget&)> samples);
    glw::Window* window() const { return window_; }
    void close();
    void remember(const std::string& path);
    void retry(ProjectType type, const std::string& path, bool introduction) { open(type, path, {}, introduction); }
    void warn(const std::string& error);

private:
    void chooseFile();
    void open(ProjectType type, std::string path, std::function<void()> forgetMissing = {}, bool introduction = true);
    std::unique_ptr<glw::Widget> examplePage();
    void forgetRecent(const std::string& path);

    glw::Application& app_;
    bool formsAvailable_;
    OpenProject openProject_;
    glw::Settings settings_;
    glw::Window* window_ = nullptr;
    std::shared_ptr<int> lifetime_ = std::make_shared<int>(0);
};

}
