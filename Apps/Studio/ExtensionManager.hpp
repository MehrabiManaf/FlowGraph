// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <functional>
#include <future>
#include <vector>
namespace glw { class Application; class Widget; }
namespace fged::gl { class Studio; }
namespace fg { class Script; }
namespace flowstudio {
// Owned by the Studio session. Closing a popup never joins a network request
// on the UI thread. Outstanding operations finish before Application teardown.
class ExtensionManager {
public:
    void show(glw::Application& app, glw::Widget& owner, fged::gl::Studio* project = nullptr);
    bool restore(glw::Application& app, glw::Widget& owner, const fg::Script& script, std::function<void()> retry);
    void start(std::function<void()> task);
private:
    std::vector<std::future<void>> tasks_;
};
}
