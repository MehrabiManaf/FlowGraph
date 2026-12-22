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
    using OpenProject = std::function<void(ProjectType, const std::string&, bool introduction)>;

    ProjectBrowser(glw::Application& app, bool formsAvailable);
    glw::Window& show(OpenProject openProject, std::function<void(glw::Widget&)> samples, const std::string& error = {});
    glw::Window* window() const { return window_; }
    void close();
    void remember(const std::string& path);

private:
    void chooseFile();
    void open(ProjectType type, std::string path, std::function<void()> forgetMissing = {}, bool introduction = true);
    std::unique_ptr<glw::Widget> examplePage();
    void forgetRecent(const std::string& path);
    void warn(const std::string& error);

    glw::Application& app_;
    bool formsAvailable_;
    OpenProject openProject_;
    glw::Settings settings_;
    glw::Window* window_ = nullptr;
    std::shared_ptr<int> lifetime_ = std::make_shared<int>(0);
};

}
