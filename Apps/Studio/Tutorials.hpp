// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <functional>
#include <memory>
#include <string_view>

namespace glw { class Application; class DockArea; class Widget; }

namespace flowstudio {

class Tutorials {
public:
    enum class Page { Script, Designer, FormLogic };
    struct Location {
        glw::DockArea* workspace = nullptr;
        glw::Widget* anchor = nullptr;
    };
    using Locate = std::function<Location(Page, std::string_view panel, bool reveal)>;

    Tutorials(glw::Application&, Locate);
    ~Tutorials();
    static std::unique_ptr<glw::Widget> wrap(std::unique_ptr<glw::Widget> workspace);
    void offer(bool form);
    void restart(bool form);
    void close();

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}
