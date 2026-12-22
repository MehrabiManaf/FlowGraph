// SPDX-License-Identifier: GPL-3.0-only
#include "FormWindows.hpp"
#include <GLWidgets/Widgets/Application.hpp>
#include <algorithm>
#include <ranges>
#include <utility>

namespace flowgui {
FormWindows::~FormWindows() {
    for (auto& entry : open_) entry.instance->open = false;
}

std::shared_ptr<FormInstance> FormWindows::track(glw::Window& window, std::shared_ptr<FormBindings> bindings,
        std::weak_ptr<FormBindings> opener, std::string name, UiDispatch post, std::function<void(std::string)> receive) {
    auto handle = std::make_shared<FormInstance>();
    handle->name = std::move(name);
    const auto weak = std::weak_ptr(handle);
    handle->close = [weak, session = weak_from_this(), post](int code) {
        post([weak, session, code] {
            const auto windows = session.lock();
            const auto target = weak.lock();
            if (!windows || !target || !target->open || windows->exiting()) return;
            auto entry = std::ranges::find(windows->open_, target, &Entry::instance);
            if (entry == windows->open_.end()) return;
            entry->code = code;
            entry->window->requestClose();
        });
    };
    handle->send = [weak, post, receive = std::move(receive)](std::string message) {
        post([weak, receive, message = std::move(message)]() mutable {
            if (auto target = weak.lock(); target && target->open) receive(std::move(message));
        });
    };
    open_.push_back({&window, std::move(bindings), handle, std::move(opener)});
    return handle;
}

std::optional<FormWindows::Entry> FormWindows::remove(const std::shared_ptr<FormBindings>& bindings) {
    const auto it = std::ranges::find(open_, bindings, &Entry::bindings);
    if (it == open_.end()) return {};
    auto entry = std::move(*it);
    open_.erase(it);
    entry.instance->open = false;
    return entry;
}

void FormWindows::finish(int lastCode) {
    if (open_.empty() && ended) std::exchange(ended, {})(exitCode_.value_or(lastCode));
}

void FormWindows::closeAll(int code) {
    if (exiting()) return;
    exitCode_ = code;
    for (auto& entry : open_) entry.window->close();
}

void FormWindows::closeNamed(const std::string& target, int code) {
    if (exiting()) return;
    for (auto& entry : std::views::reverse(open_)) {
        if (target != "form:" + entry.bindings->formId) continue;
        entry.code = code;
        entry.window->requestClose();
        return;
    }
}

void FormWindows::setExitCode(const std::shared_ptr<FormBindings>& bindings, int code) {
    auto entry = std::ranges::find(open_, bindings, &Entry::bindings);
    if (entry != open_.end()) entry->code = code;
}

bool FormWindows::contains(const std::shared_ptr<FormBindings>& bindings) const {
    return std::ranges::find(open_, bindings, &Entry::bindings) != open_.end();
}

bool FormWindows::hasForm(const std::string& id) const {
    return std::ranges::any_of(open_, [&](const auto& entry) { return entry.bindings->formId == id; });
}
}
