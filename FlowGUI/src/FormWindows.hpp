// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Form.hpp"

namespace flowgui {
// A script can retain this handle after the window closes. It never owns the
// window, its widgets, the executor or the project.
struct FormInstance {
    std::string name;
    std::atomic<bool> open{true};
    std::function<void(int)> close;
    std::function<void(std::string)> send;
};

// The UI thread owns the window list. Commands from a script are posted to
// that thread and resolved again there, in case the window closed meanwhile.
struct FormWindows : public std::enable_shared_from_this<FormWindows> {
public:
    struct Entry {
        glw::Window* window;
        std::shared_ptr<FormBindings> bindings;
        std::shared_ptr<FormInstance> instance;
        std::weak_ptr<FormBindings> opener;
        int code = 0;
    };
    ~FormWindows();
    std::function<void(int)> ended;
    std::shared_ptr<FormInstance> track(glw::Window&, std::shared_ptr<FormBindings>, std::weak_ptr<FormBindings> opener,
        std::string name, UiDispatch post, std::function<void(std::string)> receive);
    std::optional<Entry> remove(const std::shared_ptr<FormBindings>&);
    void finish(int lastCode);
    void closeAll(int code = 0);
    void closeNamed(const std::string& target, int code);
    void setExitCode(const std::shared_ptr<FormBindings>&, int code);
    bool contains(const std::shared_ptr<FormBindings>&) const;
    bool hasForm(const std::string& id) const;
    bool exiting() const { return exitCode_.has_value(); }
    glw::Window* latest() const { return open_.empty() ? nullptr : open_.back().window; }
    std::shared_ptr<FormBindings> first() const { return open_.empty() ? nullptr : open_.front().bindings; }
private:
    std::vector<Entry> open_;
    std::optional<int> exitCode_;
};
}
