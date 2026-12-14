// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <GLWidgets/Widgets/Localization.hpp>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

namespace glw { class Application; class DockArea; class Widget; }

namespace flowstudio {

class Tutorials {
public:
    enum class Page { Script, Designer, FormLogic };
    struct Demo {
        enum Kind { None, Drag, Edit, Add, Click, Search, Wire, Key, Watch, Panels };
        Kind kind = None;
        glw::LocalizedText source, target;
        glw::LocalizedText sourceDetail, targetDetail;
    };
    struct Step {
        Page page;
        const char* panel;
        glw::LocalizedText title;
        glw::LocalizedText text;
        Demo demo;
    };
    struct PracticeStep {
        Step view;
        std::function<bool()> completed;
        std::function<void()> enter;
        bool requiredLater = true;
    };
    struct Location {
        glw::DockArea* workspace = nullptr;
        glw::Widget* anchor = nullptr;
    };
    using Locate = std::function<Location(Page, std::string_view panel, bool reveal)>;

    using Introduction = std::function<std::vector<PracticeStep>(bool form)>;
    Tutorials(glw::Application&, Locate, Introduction);
    ~Tutorials();
    static std::unique_ptr<glw::Widget> wrap(std::unique_ptr<glw::Widget> workspace);
    void offer(bool form);
    void restart(bool form);
    void startSample(std::vector<PracticeStep> lesson);
    void close();

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}
