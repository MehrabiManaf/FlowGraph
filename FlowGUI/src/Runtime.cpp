// SPDX-License-Identifier: GPL-3.0-only
#include "FormLayoutView.hpp"
#include "FileIo.hpp"
#include <GLWidgets/Widgets/Application.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <algorithm>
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
    FormView(const Form& form, const std::string& path, const std::string& plugins, const UiDispatch& post)
        : post_(post) {
        const auto errors = configureRuntime(runtime_, path, plugins);
        const auto dispatch = [post, alive = std::weak_ptr<int>(alive_)](std::function<void()> action) {
            post([alive, action = std::move(action)] { if (!alive.expired()) action(); });
        };
        buildLayout(*this, form.root, [&](const FormItem& item) { return createItem(item, dispatch); });
        auto program = compileForm(runtime_, form, errors);
        for (const auto& entry : program->events) events_.insert(entry.first);
        fg::AsyncExecutor::Options options;
        options.serial = true;
        fg::AsyncExecutor::Callbacks callbacks;
        callbacks.log = [](fg::LogLevel level, const std::string& message) {
            std::osyncstream(level == fg::LogLevel::Info ? std::cout : std::cerr) << message << '\n';
        };
        callbacks.completed = [this, dispatch](const fg::Executor::Completion& done) {
            if (done.result.state == fg::TaskState::Failed)
                dispatch([this, message = done.result.error] {
                    glw::showMessage(*this, glw::tr("FlowGUI"), glw::LocalizedText(message), {glw::tr("Close")});
                });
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
private:
    void onRootChanged() override {
        if (!root() || opened_ || !events_.contains("Form.Opened")) return;
        opened_ = true;
        // Run after the preview window has opened and its debugger has attached.
        post_([this, alive = std::weak_ptr<int>(alive_)] {
            if (!alive.expired()) fire("Form.Opened");
        });
    }
    std::unique_ptr<glw::Widget> createItem(const FormItem& item, const UiDispatch& dispatch) {
        std::unique_ptr<glw::Widget> view;
        if (const auto* layout = item.layout()) {
            view = std::make_unique<glw::Widget>();
            view->setStretch(1);
            buildLayout(*view, *layout, [&](const FormItem& child) { return createItem(child, dispatch); });
        } else {
            const auto& type = findControl(standardControls(), item.control()->type);
            view = type.create(item, [this, id = item.id, alive = std::weak_ptr<int>(alive_)](std::string_view event, std::vector<fg::Value> args) {
                if (!alive.expired()) fire(id + "." + std::string(event), std::move(args));
            });
        }
        view->setVisible(item.placement.visible);
        bindItem(runtime_.registry(), item, view.get(), dispatch, &bindings_);
        return view;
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
    std::shared_ptr<fg::AsyncExecutor> executor_;
};

}

std::unique_ptr<glw::Widget> makeFormView(const Form& form, const std::string& path, const std::string& plugins, UiDispatch dispatch,
                                        std::weak_ptr<fg::AsyncExecutor>* debugTarget) {
    auto view = std::make_unique<FormView>(form, path, plugins, dispatch);
    if (debugTarget) *debugTarget = view->executor();
    return view;
}

void checkForm(const Form& form, const std::string& path, const std::string& plugins) {
    fg::Runtime runtime;
    auto errors = configureRuntime(runtime, path, plugins);
    form.forEachItem([&](const FormItem& item) { bindItem(runtime.registry(), item); });
    compileForm(runtime, form, errors);
}

glw::Window& openFormWindow(glw::Application& app, const std::string& path, const std::string& plugins) {
    auto form = Form::load(path, standardControls());
    return app.openWindow({.title = glw::LocalizedText(form.logic.name)},
                          makeFormView(form, path, plugins, [&app](auto action) { app.post(std::move(action)); }));
}
}
