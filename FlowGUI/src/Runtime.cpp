// SPDX-License-Identifier: GPL-3.0-only
#include "FormLayoutView.hpp"
#include "FileIo.hpp"
#include <GLWidgets/Widgets/Animation.hpp>
#include <GLWidgets/Widgets/Application.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/MenuBar.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <syncstream>
#include <unordered_set>

namespace flowgui {
std::vector<std::string> configureRuntime(fg::Runtime& runtime, const std::string& path, const std::string& plugins) {
    std::vector<std::string> errors;
    if (!plugins.empty()) runtime.loadPluginsFrom(plugins, &errors);
    runtime.loadPluginsFromEnvironment("FLOW_PLUGIN_PATH", &errors);
    registerFormNodes(runtime.registry());
    const auto folder = path.empty() ? std::filesystem::current_path() : std::filesystem::absolute(fg::file::path(path)).parent_path();
    runtime.registry().addFunction("Form.Asset Path", [folder](const std::string& name) {
        return fg::file::utf8((folder / fg::file::path(name)).lexically_normal());
    }, {"Path"}).makePure().withResultName("Filename");
    return errors;
}

namespace {
auto compileForm(fg::Runtime& runtime, const Form& form, const std::vector<std::string>& errors) {
    for (const auto& name : form.requiredPlugins) {
        if (std::ranges::find(runtime.loadedPlugins(), name) != runtime.loadedPlugins().end()) continue;
        std::string message = "Required FlowGraph plugin could not be loaded: " + name;
        for (const auto& error : errors) message += "\n" + error;
        throw std::runtime_error(message);
    }
    auto program = runtime.compile(form.logic);
    if (!program->ok()) {
        for (const auto& diagnostic : program->diagnostics)
            if (diagnostic.severity == fg::Diagnostic::Severity::Error) throw std::runtime_error(diagnostic.message);
    }
    return program;
}

class FormView final : public glw::Widget {
public:
    FormView(const Form& form, const std::string& path, const std::string& plugins, const UiDispatch& post,
             const FormItem* titleMenu, std::function<void(int)> onExit)
        : post_(post), heartbeatHz_(form.heartbeatHz) {
        const auto errors = configureRuntime(runtime_, path, plugins);
        const auto dispatch = [post, alive = std::weak_ptr<int>(alive_)](std::function<void()> action) {
            post([alive, action = std::move(action)] { if (!alive.expired()) action(); });
        };
        if (titleMenu) {
            auto menu = createItem(*titleMenu, dispatch, false);
            titleMenu_.reset(static_cast<glw::MenuBar*>(menu.release()));
        }
        buildFormLayout(*this, form.root, dispatch, titleMenu, false);
        auto program = compileForm(runtime_, form, errors);
        for (const auto& entry : program->events) events_.insert(entry.first);
        if (heartbeatHz_ > 0 && events_.contains(formHeartbeatEvent))
            heartbeatPending_ = std::make_shared<std::atomic_bool>(false);
        fg::AsyncExecutor::Options options;
        options.serial = true;
        fg::AsyncExecutor::Callbacks callbacks;
        callbacks.log = [](fg::LogLevel level, const std::string& message) {
            std::osyncstream(level == fg::LogLevel::Info ? std::cout : std::cerr) << message << '\n';
        };
        callbacks.completed = [this, dispatch, pending = heartbeatPending_, onExit = std::move(onExit)](const fg::Executor::Completion& done) {
            if (done.result.exited) {
                // The serial executor may already have other events queued for this form.
                done.result.task->instance().requestAbort();
                dispatch([this, onExit, code = done.result.exitCode] {
                    heartbeatTimer_.stop();
                    if (auto* ui = root(); ui && ui->host()) ui->host()->requestClose();
                    if (onExit) onExit(code);
                });
                return;
            }
            const bool heartbeat = pending && done.name == formHeartbeatEvent;
            if (done.result.state == fg::TaskState::Failed) {
                dispatch([this, heartbeat, message = done.result.error] {
                    if (heartbeat) heartbeatTimer_.stop();
                    glw::showMessage(*this, glw::tr("FlowGUI"), glw::LocalizedText(message), {glw::tr("Close")});
                });
            } else if (heartbeat) {
                pending->store(false, std::memory_order_relaxed);
            }
        };
        executor_ = std::make_shared<fg::AsyncExecutor>(program, std::move(callbacks), nullptr, options);
        executor_->inspect([this](fg::Executor& executor) {
            executor.instance().setUserData(&bindings_);
            executor.instance().setDebugHooks(nullptr);
            executor.instance().setLimits({.maxContainerSize = 50000, .maxStringLength = 1000000, .maxTaskSeconds = 5});
        });
    }
    ~FormView() override { alive_.reset(); }
    std::weak_ptr<fg::AsyncExecutor> executor() const { return executor_; }
    std::unique_ptr<glw::MenuBar> takeTitleMenu() { return std::move(titleMenu_); }
private:
    void onStyleChanged() override {
        if (const auto* ui = context())
            bindings_.chartPalette.store(std::make_shared<const FormBindings::ChartPalette>(ui->theme.chart.series));
    }

    void onRootChanged() override {
        if (!root()) {
            heartbeatTimer_.stop();
            return;
        }
        onStyleChanged();
        if (!opened_) {
            opened_ = true;
            // Run after the preview window has opened and its debugger has attached.
            if (events_.contains("Form.Opened")) {
                post_([this, alive = std::weak_ptr<int>(alive_)] {
                    if (!alive.expired()) fire("Form.Opened");
                });
            }
        }
        if (heartbeatPending_ && context()->scheduler) {
            const auto interval = std::chrono::duration_cast<glw::Duration>(std::chrono::duration<double>(1.0 / heartbeatHz_));
            heartbeatTimer_.start(*context()->scheduler, interval, [this] {
                // Keep at most one queued or running heartbeat, including while the debugger is stopped.
                if (!heartbeatPending_->exchange(true, std::memory_order_relaxed))
                    executor_->postEvent(formHeartbeatEvent);
            }, true);
        }
    }
    std::unique_ptr<glw::Widget> createItem(const FormItem& item, const UiDispatch& dispatch, bool inDock,
                                         const FormItem* titleMenu = nullptr) {
        if (&item == titleMenu) {
            auto placeholder = std::make_unique<glw::Widget>();
            placeholder->setVisible(false);
            return placeholder;
        }
        const auto fireEvent = [this, id = item.id, alive = std::weak_ptr<int>(alive_)](std::string_view event, std::vector<fg::Value> args) {
            if (!alive.expired()) fire(id + "." + std::string(event), std::move(args));
        };
        std::unique_ptr<glw::Widget> view;
        if (const auto* layout = item.layout()) {
            if (layout->kind == LayoutKind::Tabs) {
                auto tabs = std::make_unique<FormTabView>(*layout, [&](const FormItem& page) {
                    return createItem(page, dispatch, inDock, titleMenu);
                });
                tabs->setOnUserTabChanged([fireEvent](std::string key) { fireEvent("Active Tab Changed", {std::move(key)}); });
                view = std::move(tabs);
            } else {
                view = std::make_unique<glw::Widget>();
                view->setStretch(1);
                buildFormLayout(*view, *layout, dispatch, titleMenu, inDock);
            }
        } else {
            const auto& type = findControl(standardControls(), item.control()->type);
            view = type.create(item, fireEvent);
        }
        view->setVisible(item.placement.visible);
        bindItem(runtime_.registry(), item, view.get(), dispatch, &bindings_);
        return view;
    }

    void buildFormLayout(glw::Widget& owner, const FormLayout& layout, const UiDispatch& dispatch,
                         const FormItem* titleMenu, bool inDock) {
        const auto create = [&](const FormItem& item) { return createItem(item, dispatch, inDock, titleMenu); };
        if (layout.docks.empty() && !layout.scroll) {
            buildLayout(owner, layout, create);
            return;
        }
        std::unique_ptr<glw::Widget> center = std::make_unique<glw::Widget>();
        buildLayout(*center, layout, create);
        if (layout.scroll) center = makeScrollArea(*layout.scroll, std::move(center));
        if (layout.docks.empty()) {
            owner.add(std::move(center));
            return;
        }
        auto area = std::make_unique<FormDockArea>();
        area->setCenter(std::move(center));
        for (const auto& dock : layout.docks) {
            auto content = std::make_unique<FormDockContent>(*area, dock.id);
            buildFormLayout(*content, *dock.layout(), dispatch, titleMenu, true);
            bindItem(runtime_.registry(), dock, content.get(), dispatch, &bindings_);
            area->addDock(dock, std::move(content));
        }
        if (inDock) owner.add(frameNestedDockArea(std::move(area)));
        else owner.add(std::move(area));
    }

    void fire(const std::string& event, std::vector<fg::Value> args = {}) {
        if (events_.contains(event)) executor_->postEvent(event, std::move(args));
    }
    fg::Runtime runtime_;
    UiDispatch post_;
    bool opened_ = false;
    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
    std::unordered_set<std::string> events_;
    FormBindings bindings_;
    std::unique_ptr<glw::MenuBar> titleMenu_;
    double heartbeatHz_;
    std::shared_ptr<std::atomic_bool> heartbeatPending_;
    glw::Timer heartbeatTimer_;
    std::shared_ptr<fg::AsyncExecutor> executor_;
};

}

std::unique_ptr<glw::Widget> makeFormView(const Form& form, const std::string& path, const std::string& plugins, UiDispatch dispatch,
                                        std::weak_ptr<fg::AsyncExecutor>* debugTarget, std::function<void(int)> onExit) {
    auto view = std::make_unique<FormView>(form, path, plugins, dispatch, nullptr, std::move(onExit));
    if (debugTarget) *debugTarget = view->executor();
    return view;
}

void checkForm(const Form& form, const std::string& path, const std::string& plugins) {
    fg::Runtime runtime;
    auto errors = configureRuntime(runtime, path, plugins);
    form.forEachItem([&](const FormItem& item) { bindItem(runtime.registry(), item); });
    compileForm(runtime, form, errors);
}

glw::Window& openFormWindow(glw::Application& app, const std::string& path, const std::string& plugins,
                           std::function<void(int)> onExit) {
    auto form = Form::load(path, standardControls());
    return openFormWindow(app, {.title = glw::LocalizedText(form.logic.name)}, form, path, plugins, nullptr, std::move(onExit));
}

glw::Window& openFormWindow(glw::Application& app, const glw::WindowOptions& options, const Form& form,
                           const std::string& path, const std::string& plugins,
                           std::weak_ptr<fg::AsyncExecutor>* debugTarget, std::function<void(int)> onExit) {
    auto view = std::make_unique<FormView>(form, path, plugins, [&app](auto action) { app.post(std::move(action)); },
                                          form.titleBarMenu(), std::move(onExit));
    if (debugTarget) *debugTarget = view->executor();
    auto titleMenu = view->takeTitleMenu();
    auto& window = app.openWindow(options, std::move(view));
    if (titleMenu) window.setMenuBar(std::move(titleMenu));
    return window;
}
}
