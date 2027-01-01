// SPDX-License-Identifier: GPL-3.0-only
#include "FormLayoutView.hpp"
#include "FormWindows.hpp"
#include "EmbeddedEvents.hpp"
#include "ControlSupport.hpp"
#include "ItemRow.hpp"
#include <mutex>
#include <GLWidgets/Charts/Chart.hpp>
#include <ranges>
#include <filesystem>
#include "FileIo.hpp"
#include <GLWidgets/Widgets/Application.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/CollapsiblePanel.hpp>
#include <GLWidgets/Widgets/MenuBar.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Text/Font.hpp>
#include <GLWidgets/Text/TextLayout.hpp>
#include <GLWidgets/Widgets/RadioButton.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <GLWidgets/Widgets/TextEdit.hpp>
#include <algorithm>
#include <chrono>
#include <iostream>
#include <syncstream>
#include <unordered_set>

namespace flowgui {
namespace {
struct TimerReference {
    std::string name;
    std::function<void(bool, bool)> setActive;
    std::function<void(double)> setInterval;
};

auto timerInterval(double milliseconds) {
    return std::chrono::ceil<std::chrono::steady_clock::duration>(
        std::chrono::duration<double, std::milli>(milliseconds));
}

void registerTimerNodes(fg::Registry& registry) {
    auto timer = registry.registerClass<TimerReference>("FormTimer", "UI|Timers");
    timer.toString([](const TimerReference& target) { return target.name; });
    timer.method("Start", [](TimerReference& target) { target.setActive(true, true); })
        .describe("Starts the timer from the beginning of its interval.");
    timer.method("Stop", [](TimerReference& target) { target.setActive(false, false); })
        .describe("Stops future timeouts. A handler already dispatched may finish.");
    timer.method("Set Active", [](TimerReference& target, bool active) { target.setActive(active, false); }, {"Active"})
        .describe("Starts or stops the timer. Starting an already active timer leaves its deadline unchanged.");
    timer.method("Set Interval", [](TimerReference& target, double milliseconds) {
        if (!FormTimer::validInterval(milliseconds)) throw fg::ScriptError("Timer interval must be between 0 and 86400000 milliseconds.");
        target.setInterval(milliseconds);
    }, {"Milliseconds"}).describe("Sets the interval in milliseconds and restarts an active timer. Zero fires as soon as the worker is ready.");
}
}

void bindTimer(fg::Registry& registry, const FormTimer& timer) {
    registry.addTransientEvent(timer.event());
    registry.addHostVariable(timer.key(), timer.displayName(), "FormTimer",
        [key = timer.key()](fg::Instance& instance) -> fg::Value {
            const auto* bindings = static_cast<const FormBindings*>(instance.userData());
            if (bindings) return bindings->target(key);
            throw fg::ScriptError("Form timer is unavailable: " + key);
        }, "Timer");
}

void registerProjectForm(fg::Registry& reg, const std::string& id, const Form& form, bool qualifyTitles) {
    const auto prefix = qualifyTitles ? form.logic.name + " / " : std::string{};
    reg.addTransientEvent(formKey(id, "Form.Opened"));
    reg.addTransientEvent(formKey(id, "Form.Closed"), {{"Exit Code", "int"}, {"Instance", "FormInstance"}});
    reg.addTransientEvent(formKey(id, "Form.Message"), {{"Message", "string"}});
    form.forEachItem([&](const FormItem& item) {
        auto named = item;
        named.id = formKey(id, item.id);
        named.name = prefix + (item.displayTitle().empty() ? item.id : item.displayTitle());
        bindItem(reg, named);
    });
    for (auto timer : form.timers) {
        timer.name = prefix + timer.displayName();
        timer.id = formKey(id, timer.id);
        bindTimer(reg, timer);
    }
}

std::vector<std::string> configureRuntime(fg::Runtime& runtime, const std::string& path, const std::string& plugins) {
    return configureRuntime(runtime, path, plugins, fg::extensions::bundledPackages(plugins));
}

std::vector<std::string> configureRuntime(fg::Runtime& runtime, const std::string& path, const std::string& plugins,
                                          const fg::extensions::Packages& packages) {
    std::vector<std::string> errors;
    fg::extensions::loadApplicationPlugins(runtime, plugins, packages, errors);
    runtime.loadPluginsFromEnvironment("FLOW_PLUGIN_PATH", &errors);
    registerFormNodes(runtime.registry(), false);
    registerTimerNodes(runtime.registry());
    const auto folder = path.empty() ? std::filesystem::current_path() : std::filesystem::absolute(fg::file::path(path)).parent_path();
    runtime.registry().addFunction("Form.Asset Path", [folder](const std::string& name) {
        return fg::file::utf8((folder / fg::file::path(name)).lexically_normal());
    }, {"Path"}).makePure().withResultName("Filename");
    loadPluginUi(runtime, errors, packages);
    fg::extensions::loadModules(runtime, packages, true);
    return errors;
}

namespace {
namespace fs = std::filesystem;
using Ancestors = std::vector<std::pair<fs::path, std::string>>;

fs::path resolveForm(const PluginForms& controls, const std::string& path, const std::string& source) {
    if (source.empty()) throw std::runtime_error("Choose a .flowui file for the user control.");
    if (source.starts_with("plugin:")) return fg::file::path(controls.filename(source));
    const auto base = path.empty() ? fs::current_path() : fs::absolute(fg::file::path(path)).parent_path();
    return (base / fg::file::path(source)).lexically_normal();
}

Ancestors ancestry(Ancestors parents, const std::string& path, const std::string& id = {}) {
    if (parents.size() >= Form::maxDepth) throw std::runtime_error("Forms are nested too deeply.");
    if (path.empty() && id.empty()) return parents;
    const auto file = std::pair{path.empty() ? fs::path{} : fs::weakly_canonical(fg::file::path(path)), id};
    if (std::ranges::find(parents, file) != parents.end()) throw std::runtime_error("Recursive form reference: " + path);
    parents.push_back(file);
    return parents;
}

auto compileApplication(fg::Runtime& runtime, const FormProject& project, const std::vector<std::string>& errors, const PluginForms& plugins) {
    for (const auto& [id, form] : project.forms) {
        for (const auto& name : form.requiredPlugins) {
            if (std::ranges::find(runtime.loadedPlugins(), name) != runtime.loadedPlugins().end()) continue;
            std::string message = "Required FlowGraph plugin could not be loaded: " + name;
            for (const auto& error : errors) message += "\n" + error;
            throw std::runtime_error(message);
        }
        registerProjectForm(runtime.registry(), id, form, project.forms.size() > 1);
    }
    // Only the designer needs the full list of available events. A running application
    // needs bindings for the entries actually used in its graph.
    std::unordered_set<std::string> handlers;
    for (const auto& graph : project.logic.graphs)
        for (const auto& node : graph.nodes)
            if (node.def.starts_with("event:") && std::ranges::count(node.def, '.') >= 2)
                handlers.insert(node.def.substr(6));
    if (!handlers.empty()) {
        for (const auto& [key, event] : embeddedEvents(project, plugins))
            if (handlers.contains(key)) bindEmbeddedEvent(runtime.registry(), key, event);
    }
    for (const auto& action : project.actions) bindAction(runtime.registry(), action);
    auto program = runtime.compile(project.logic);
    if (!program->ok()) {
        for (const auto& diagnostic : program->diagnostics)
            if (diagnostic.severity == fg::Diagnostic::Severity::Error)
                throw std::runtime_error(diagnostic.graph + ": " + diagnostic.message);
    }
    return program;
}

// Account for queued UI work across all forms, including views that close
// before their work is dispatched. The remaining timers must still resume.
class UpdateBacklog {
    std::mutex mutex_;
    std::size_t pending_ = 0;
    static constexpr std::size_t limit = 64;
public:
    void acquire(fg::AsyncExecutor& worker) {
        std::lock_guard lock(mutex_);
        if (++pending_ == limit) worker.suspendEventTimers(true);
    }
    void release(fg::AsyncExecutor& worker) {
        std::lock_guard lock(mutex_);
        if (--pending_ == limit - 1) worker.suspendEventTimers(false);
    }
};

// Only the worker adds commands. The UI takes a snapshot before touching any
// widget, so new values never extend the frame currently being drawn.
class FormUpdates {
    using Part = controls::PartUpdate;
    struct Batch {
        controls::Binding binding;
        Part::Values values;
        std::map<Part::Path, std::size_t> indices;
        std::size_t sequence = 0;
        bool sealed = false;

        void add(Part& part) {
            const auto [it, inserted] = indices.try_emplace(part.path, values.size());
            if (inserted) values.push_back({std::move(part.path), part.value, ++sequence});
            else {
                auto& last = values[it->second];
                last.value = part.value;
                last.sequence = ++sequence;
            }
        }
    };
    std::mutex mutex_;
    std::map<controls::Binding, std::shared_ptr<Batch>> batches_;
    std::unordered_set<controls::Binding> refreshes_;

public:
    void enqueue(std::function<void()> action, const UiDispatch& post, std::weak_ptr<int> alive,
                 const std::shared_ptr<fg::AsyncExecutor>& worker, const std::shared_ptr<UpdateBacklog>& backlog) {
        {
            std::lock_guard lock(mutex_);
            if (auto* part = action.target<Part>()) {
                auto& current = batches_[part->binding];
                // Only a single path is unambiguous. Another key or label can
                // alias it, and other commands below discard this information.
                if (current && current->values.size() == 1) {
                    const auto& last = current->values.front();
                    if (last.value == part->value && last.path == part->path) return;
                }
                if (current && !current->sealed && current->values.size() < 256) {
                    current->add(*part);
                    return;
                }
                current = std::make_shared<Batch>();
                current->binding = part->binding;
                current->add(*part);
                action = [this, batch = current, apply = part->apply] {
                    {
                        std::lock_guard guard(mutex_);
                        const auto it = batches_.find(batch->binding);
                        // Keep at most one assignment per widget to recognize
                        // a repeated timer write. The UI now owns the snapshot.
                        if (it != batches_.end() && it->second == batch) {
                            if (batch->values.size() == 1) batch->sealed = true;
                            else batches_.erase(it);
                        }
                    }
                    if (batch->binding->widget) apply(*batch->binding->widget, batch->values);
                };
            } else if (const auto* refresh = action.target<controls::ValueRefresh>()) {
                if (!refreshes_.insert(refresh->binding).second) return;
            } else {
                // Reads, removes, appends, etc. must observe the preceding writes in order.
                batches_.clear();
            }
        }
        // The debugger can synchronously inspect the worker. Throttle timers
        // without waiting for the UI thread to process any commands.
        backlog->acquire(*worker);
        post([this, alive, weak = std::weak_ptr(worker), backlog, action = std::move(action)] {
            if (auto executor = weak.lock()) backlog->release(*executor);
            if (alive.expired()) return;
            {
                std::lock_guard lock(mutex_);
                if (const auto* refresh = action.target<controls::ValueRefresh>()) refreshes_.erase(refresh->binding);
            }
            action();
        });
    }
};

// The serial script worker owns the buffer. A batch can include both sides of
// a comparison, but cannot cross a form, a different UI command or an event.
class TextBatch {
    std::vector<std::function<void()>> blocks_;
    UiDispatch submit_;
    const FormUpdates* owner_ = nullptr;
    std::int64_t limit_ = 0;
public:
    void flush() {
        if (blocks_.empty()) return;
        auto submit = std::move(submit_);
        owner_ = nullptr;
        submit([blocks = std::exchange(blocks_, {})] {
            for (const auto& append : blocks) append();
        });
    }

    void dispatch(const FormUpdates* owner, const UiDispatch& submit, std::function<void()> action) {
        auto* append = action.target<controls::TextAppend>();
        if (!append || append->batchSize == 1) {
            flush();
            submit(std::move(action));
            return;
        }
        if (owner_ != owner || limit_ != append->batchSize) flush();
        if (blocks_.empty()) {
            owner_ = owner;
            limit_ = append->batchSize;
            submit_ = submit;
        }
        blocks_.push_back(std::move(append->apply));
        if (limit_ && blocks_.size() >= static_cast<std::size_t>(limit_)) flush();
    }
};

// Floating docks have their own event route, outside the form root.
class ContextDock final : public FormDockContent {
public:
    using FormDockContent::FormDockContent;
    std::function<void(glw::Widget&, glw::MouseEvent&)> preview;
private:
    void onPreviewMouse(glw::MouseEvent& event) override { if (preview) preview(*this, event); }
};

// All views of the same project share this program, VM, event queue and debug target.
struct ProjectRun {
    fg::Runtime runtime;
    PluginForms pluginForms;
    std::unordered_set<std::string> events;
    std::shared_ptr<fg::AsyncExecutor> executor;
    std::mutex mutex;
    std::vector<std::weak_ptr<FormBindings>> live;
    FormActions actions;
    std::shared_ptr<FormBindings> primary;
    std::shared_ptr<FormWindows> windows;
    std::shared_ptr<UpdateBacklog> backlog = std::make_shared<UpdateBacklog>();
    std::shared_ptr<TextBatch> textBatch = std::make_shared<TextBatch>();
    fg::Executor* scheduler = nullptr; // accessed only on the script thread

    ProjectRun(const FormProject& project, const std::string& path, const std::string& plugins,
               std::shared_ptr<FormWindows> session) : windows(std::move(session)) {
        const auto packages = fg::extensions::applicationPackages(plugins, project.logic);
        auto errors = configureRuntime(runtime, path, plugins, packages);
        pluginForms = PluginForms(runtime, packages);
        auto program = compileApplication(runtime, project, errors, pluginForms);
        for (const auto& entry : program->events) events.insert(entry.first);
        fg::AsyncExecutor::Options options;
        options.serial = true;
        fg::AsyncExecutor::Callbacks callbacks;
        callbacks.log = [](fg::LogLevel level, const std::string& message) {
            std::osyncstream(level == fg::LogLevel::Info ? std::cout : std::cerr) << message << '\n';
        };
        callbacks.completed = [this](const fg::Executor::Completion& done) {
            textBatch->flush();
            if (!done.result.exited && done.result.state != fg::TaskState::Failed) return;
            auto* source = static_cast<FormBindings*>(done.context ? done.context.get() : scheduler->instance().userData());
            if (!source) return;
            if (done.result.exited) {
                if (source->exitApplication || (!windows && source == primary.get())) {
                    // Abort the dialog's waiting caller and all other forms before the next event can run.
                    scheduler->abortAll();
                    scheduler->instance().requestAbort();
                    executor->suspendEventTimers(true);
                    if (windows) {
                        primary->closeForm({}, done.result.exitCode);
                        return;
                    }
                    source = primary.get();
                } else if (done.context) scheduler->abortContext(done.context);
            }
            if (source->completed) source->completed(done.result);
        };
        executor = std::make_shared<fg::AsyncExecutor>(program, std::move(callbacks), nullptr, options);
        executor->inspect([this](fg::Executor& worker) {
            scheduler = &worker;
            worker.instance().setDebugHooks(nullptr);
            worker.instance().setLimits({.maxStringLength = 1000000});
        });
    }
    ~ProjectRun() { executor->stop(); }

    fg::Value lookup(const std::string& key) {
        std::lock_guard lock(mutex);
        // Within the originating form its own instance always wins. Other forms address the newest live instance.
        for (auto it = live.rbegin(); it != live.rend(); ++it) {
            auto sender = it->lock();
            if (!sender) continue;
            if (auto found = sender->controls.find(key); found != sender->controls.end()) return found->second;
            if (auto found = sender->timers.find(key); found != sender->timers.end()) return found->second;
        }
        throw fg::ScriptError("The form containing " + key + " is not open.");
    }
};

glw::WindowOptions formWindowOptions(glw::Application& app, const Form& form, glw::WindowOptions options) {
    if (form.fixedSize) {
        options.size = *form.fixedSize;
        options.resizable = false;
    }
    if (form.colors || form.style)
        options.theme = std::make_shared<glw::Theme>(glw::Theme::of(form.colors.value_or(app.colorScheme()),
                                                                    form.style.value_or(app.style())));
    return options;
}

class FormView final : public glw::Widget {
public:
    // Design surface: build the actual controls without binding a script, allocating a worker or starting timers.
    FormView(const FormProject& project, const std::string& id, int depth, const PluginForms* plugins)
        : app_(nullptr), designProject_(&project), designPlugins_(plugins), designDepth_(depth) {
        if (depth > Form::maxDepth) throw std::runtime_error("Forms are nested too deeply.");
        const auto& form = project.forms.at(id);
        actions_ = makeActions(project.actions);
        setHitTestVisible(false);
        buildFormLayout(*this, form.root, {}, nullptr, false);
        designProject_ = nullptr;
        designPlugins_ = nullptr;
    }
    FormView(const Form& form, const std::string& path, const std::string& plugins, const UiDispatch& post,
             const FormItem* titleMenu, std::function<void(int)> onExit, glw::Application* app = nullptr,
             Ancestors parents = {}, bool embedded = false, std::function<void(std::string)> send = {},
             std::shared_ptr<const FormProject> project = {}, const std::string& id = {}, std::shared_ptr<ProjectRun> run = {},
             std::shared_ptr<FormWindows> session = {}, const controls::Item& itemContext = {})
        : run_(run ? run : std::make_shared<ProjectRun>(*project, path, plugins, std::move(session))), id_(id),
          post_(post), app_(app), path_(path), plugins_(plugins), ancestors_(ancestry(std::move(parents), path, id)),
          project_(std::move(project)), executor_(run_->executor) {
        const UiDispatch submit = [updates = updates_, backlog = run_->backlog, post, worker = std::weak_ptr(executor_),
                                     alive = std::weak_ptr<int>(alive_)](std::function<void()> action) {
            if (alive.expired()) return;
            if (auto executor = worker.lock()) updates->enqueue(std::move(action), post, alive, executor, backlog);
        };
        const UiDispatch dispatch = [batch = run_->textBatch, owner = updates_.get(), submit](std::function<void()> action) {
            batch->dispatch(owner, submit, std::move(action));
        };
        bindings_->formId = id;
        bindings_->project = project_;
        bindings_->item = itemContext;
        bindings_->otherControl = [run = run_.get()](const auto& key) { return run->lookup(key); };
        if (send) bindings_->sendToParent = [send, dispatch](std::string text) {
            dispatch([send, text = std::move(text)] { send(text); });
        };
        if (app) bindings_->closeForm = [post, session = std::weak_ptr(run_)](std::string target, int code) {
            post([session, target = std::move(target), code] {
                const auto run = session.lock();
                if (!run || !run->windows) return;
                if (target.empty()) run->windows->closeAll(code);
                else run->windows->closeNamed(target, code);
            });
        };
        if (app) bindings_->openForm = [this, dispatch](std::string source, bool modal, FormBindings::Opened answer) {
            dispatch([this, source = std::move(source), modal, answer] {
                try { openLinked(source, modal, answer); }
                catch (const std::exception& error) { answer({}, error.what(), {}); }
            });
        };
        bindings_->notify = [this, dispatch](std::string message, std::int64_t milliseconds) {
            dispatch([this, message = std::move(message), milliseconds] {
                notificationTimer_.stop();
                notification_ = message;
                invalidatePaint();
                if (!message.empty() && scheduler() && milliseconds > 0)
                    notificationTimer_.start(*scheduler(), std::chrono::milliseconds(std::min<std::int64_t>(milliseconds, 86400000)), [this] {
                        notification_.clear();
                        invalidatePaint();
                    });
            });
        };
        if (!run) {
            // One action object per application, even if a form is opened more than once.
            // Its handler outlives secondary windows and runs in the application context.
            run_->actions = makeActions(project_->actions, [weak = std::weak_ptr(run_)]
                    (std::string_view event, std::vector<fg::Value> args) {
                const auto app = weak.lock();
                if (app && app->primary && app->events.contains(std::string(event)))
                    app->executor->postEvent(std::string(event), std::move(args), app->primary);
            });
        }
        actions_ = run_->actions;
        for (const auto& action : project_->actions)
            attachAction(run_->runtime.registry(), action.key(), actions_.at(action.id), dispatch, *bindings_);
        bindings_->message = [this, dispatch](std::string title, std::string message, bool question, FormBindings::Answer answer) {
            dispatch([this, title = std::move(title), message = std::move(message), question, answer = std::move(answer)] {
                std::vector<glw::LocalizedText> buttons;
                if (question) buttons = {glw::tr("Yes"), glw::tr("No"), glw::tr("Cancel")};
                else buttons = {glw::tr("OK")};
                if (!glw::showMessage(*this, glw::LocalizedText(title), glw::LocalizedText(message), std::move(buttons),
                                      [answer](auto index) { answer(index, {}); }))
                    answer({}, "This form cannot open a modal dialog.");
            });
        };
        bindings_->chooseFile = [this, dispatch, app](glw::platform::FileDialogRequest request, auto answer) {
            dispatch([this, app, request = std::move(request), answer = std::move(answer)]() mutable {
                auto* window = root() ? dynamic_cast<glw::Window*>(root()->host()) : nullptr;
                if (app && window) app->showFileDialog(std::move(request), std::move(answer), window);
                else answer({.error = "This form has no window for the file dialog."});
            });
        };
        for (const auto& timer : form.timers) {
            const auto event = formKey(id_, timer.event());
            const auto sender = std::weak_ptr(bindings_);
            const auto worker = std::weak_ptr(executor_);
            auto reference = std::make_shared<TimerReference>(TimerReference{
                timer.displayName(), [worker, sender, event](bool active, bool restart) {
                    auto executor = worker.lock();
                    auto context = sender.lock();
                    if (!executor || !context) return;
                    if (active) executor->startEventTimer(event, restart, context);
                    else executor->stopEventTimer(event, context);
                }, [worker, sender, event, repeat = timer.repeat, bound = run_->events.contains(event)](double milliseconds) {
                    auto executor = worker.lock();
                    auto context = sender.lock();
                    if (bound && executor && context) executor->configureEventTimer(event, timerInterval(milliseconds), repeat, context);
                }
            });
            bindings_->timers.emplace(formKey(id_, timer.key()), run_->runtime.registry().wrap(std::move(reference)));
        }
        if (titleMenu) {
            auto menu = createItem(*titleMenu, dispatch, false);
            titleMenu_.reset(static_cast<glw::MenuBar*>(menu.release()));
        }
        buildFormLayout(*this, form.root, dispatch, titleMenu, false);
        bindings_->completed = [this, dispatch, embedded, onExit = std::move(onExit), weak = std::weak_ptr(bindings_),
                                worker = std::weak_ptr(executor_)](const fg::RunResult& result) {
            if (result.exited) {
                if (auto executor = worker.lock()) executor->removeContext(weak.lock());
                dispatch([this, onExit, embedded, code = result.exitCode] {
                    if (run_->windows) run_->windows->setExitCode(bindings_, code);
                    if (!embedded) {
                        if (auto* ui = root(); ui && ui->host()) {
                            if (auto* dialog = dynamic_cast<glw::Dialog*>(ui->content())) dialog->close(code == 0 ? 0 : 1);
                            else ui->host()->requestClose();
                        }
                    }
                    if (onExit) onExit(code);
                });
            } else if (result.state == fg::TaskState::Failed) {
                dispatch([this, message = result.error] {
                    glw::showMessage(*this, glw::tr("FlowGUI"), glw::LocalizedText(message), {glw::tr("Close")});
                });
            }
        };
        if (!run) {
            run_->primary = bindings_;
            executor_->inspect([this](fg::Executor& ex) { ex.instance().setUserData(bindings_.get()); });
        }
        // Never let a control lookup from elsewhere pick an arbitrary recycled row.
        if (!itemContext) {
            std::lock_guard lock(run_->mutex);
            run_->live.push_back(bindings_);
        }
        for (const auto& timer : form.timers) {
            auto event = formKey(id_, timer.event());
            if (!run_->events.contains(event)) continue;
            executor_->configureEventTimer(event, timerInterval(timer.intervalMs), timer.repeat, bindings_);
            if (timer.startOnOpen) autoStartTimers_.push_back(std::move(event));
        }
    }
    ~FormView() override {
        if (shortcutRoot_) shortcutRoot_->removeShortcuts(this);
        alive_.reset();
        bindings_->invalidateControls();
        if (executor_) {
            executor_->removeContext(bindings_);
            std::lock_guard lock(run_->mutex);
            std::erase_if(run_->live, [this](const auto& weak) { return weak.expired() || weak.lock() == bindings_; });
        }
    }
    std::weak_ptr<fg::AsyncExecutor> executor() const { return executor_; }
    std::unique_ptr<glw::MenuBar> takeTitleMenu() { return std::move(titleMenu_); }
    std::shared_ptr<FormInstance> trackWindow(glw::Window& window, std::weak_ptr<FormBindings> opener = {}) {
        if (!run_->windows) run_->windows = std::make_shared<FormWindows>();
        return run_->windows->track(window, bindings_, std::move(opener), project_->forms.at(id_).logic.name, post_,
            [this, alive = std::weak_ptr(alive_)](std::string message) {
                if (!alive.expired()) fire("Form.Message", {std::move(message)});
            });
    }
private:
    void onWindowClosing() override {
        if (!run_ || !run_->windows) return;
        auto& session = *run_->windows;
        auto closed = session.remove(bindings_);
        if (!closed) return;
        executor_->removeContext(bindings_);
        if (!session.first()) {
            // The completion handler can stop the preview executor. Detach the last context first.
            session.finish(closed->code);
            return;
        }
        if (session.exiting()) return;
        // Keep shared actions and events without an explicit sender bound to a live window.
        if (run_->primary == bindings_) {
            const auto next = session.first();
            executor_->inspect([&](fg::Executor& worker) {
                run_->primary = next;
                worker.instance().setUserData(next.get());
            });
        }
        const auto event = formKey(id_, "Form.Closed");
        if (run_->events.contains(event)) {
            auto receiver = closed->opener.lock();
            if (!session.contains(receiver)) receiver = run_->primary;
            executor_->postEvent(event, {closed->code, run_->runtime.registry().wrap(closed->instance)}, receiver);
        }
    }
    void openLinked(const std::string& source, bool modal, const FormBindings::Opened& answer) {
        if (!project_) throw std::runtime_error("No form project is open.");
        const auto& form = project_->resolve(source);
        const auto send = [this, alive = std::weak_ptr<int>(alive_)](std::string message) {
            if (!alive.expired()) fire("Form.Message", {std::move(message)});
        };
        // A surviving window can reopen its former parent. Keep the recursion guard for live ancestors.
        auto parents = ancestors_;
        if (run_->windows) {
            std::erase_if(parents, [&](const auto& ancestor) {
                return ancestor.second != id_ && ancestor.second == source.substr(5) &&
                       !run_->windows->hasForm(ancestor.second);
            });
        }
        auto child = std::make_unique<FormView>(form, path_, plugins_, post_, modal ? nullptr : form.titleBarMenu(),
            std::function<void(int)>{}, app_, std::move(parents), false, send, project_, source.substr(5), run_);
        const auto title = glw::LocalizedText(form.logic.name);
        if (modal) {
            if (form.fixedSize) {
                child->setFixedWidth(form.fixedSize->width);
                child->setFixedHeight(form.fixedSize->height);
            } else child->setMinimumSize({320, 150});
            if (!glw::showDialog(*this, {.title = title, .content = std::move(child),
                    .buttons = {glw::tr("OK"), glw::tr("Cancel")}, .onClosed = [answer](auto choice) { answer(choice, {}, {}); }}))
                answer({}, "Cannot open a custom dialog here.", {});
            return;
        }
        auto menu = child->takeTitleMenu();
        auto* view = child.get();
        auto& window = app_->openWindow(formWindowOptions(*app_, form, {.title = title}), std::move(child));
        auto instance = view->trackWindow(window, bindings_);
        if (menu) window.setMenuBar(std::move(menu));
        answer(0, {}, std::move(instance));
    }
    void contextMenu(glw::Widget& owner, glw::MouseEvent& event) {
        if (event.type != glw::MouseEventType::Press || event.button != glw::platform::MouseButton::Right ||
            !owner.root() || contextMenus_.empty()) return;
        auto* target = owner.root()->widgetAt(owner.mapToRoot(event.position));
        for (; target; target = target->parent()) {
            const auto it = contextMenus_.find(target);
            if (it == contextMenus_.end()) continue;
            event.handled = true;
            glw::showContextMenu(owner, event.position, it->second);
            return;
        }
    }
    void onPreviewMouse(glw::MouseEvent& event) override { contextMenu(*this, event); }
    void paintOver(glw::PaintContext& context) override {
        if (notification_.empty() || size().width < 64 || size().height < 36) return;
        const float width = std::min(380.0f, size().width - 44);
        const glw::text::TextLayout text(notification_, {{&context.ui.fonts.defaultFont()}, 14}, {.maxWidth = width});
        const float height = std::min(size().height - 12, text.size().height + 20);
        const glw::Rect rect{(size().width - width - 24) / 2, size().height - height - 10, width + 24, height};
        const auto& colors = context.ui.theme.palette;
        context.painter.fillRoundedRect(rect, 7, colors.base);
        context.painter.strokeRoundedRect(rect, 7, 1.5f, colors.accent);
        context.painter.pushClip(rect.inflated(-5));
        context.drawText(text, {rect.x + 12, rect.y + 10}, colors.text);
        context.painter.popClip();
    }
    void onStyleChanged() override {
        if (const auto* ui = context())
            bindings_->chartPalette.store(std::make_shared<const FormBindings::ChartPalette>(ui->theme.chart.series));
    }

    void onRootChanged() override {
        if (!executor_) return;
        if (shortcutRoot_) shortcutRoot_->removeShortcuts(this);
        shortcutRoot_ = root();
        if (shortcutRoot_) {
            // Context-only actions and actions on another form also have application shortcuts.
            std::vector<std::shared_ptr<glw::Action>> shortcuts;
            for (const auto& [id, action] : actions_)
                if (!action->shortcut().empty()) shortcuts.push_back(action);
            if (!shortcuts.empty()) shortcutRoot_->addShortcuts(this, std::move(shortcuts));
        }
        if (!root()) {
            for (const auto& event : autoStartTimers_) executor_->stopEventTimer(event, bindings_);
            return;
        }
        onStyleChanged();
        if (!opened_) {
            opened_ = true;
            // Run after the preview window has opened and its debugger has attached.
            if (run_->events.contains(formKey(id_, "Form.Opened")) || !autoStartTimers_.empty()) {
                post_([this, alive = std::weak_ptr<int>(alive_)] {
                    if (alive.expired() || !root()) return;
                    fire("Form.Opened");
                    for (const auto& event : autoStartTimers_) executor_->startEventTimer(event, true, bindings_);
                });
            }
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
            if (alive.expired()) return;
            const auto name = id + "." + std::string(event);
            // Only the direct host subscribes. A control's own Logic remains independent.
            if (parentEvent_) parentEvent_(name, args);
            fire(name, std::move(args));
        };
        std::unique_ptr<glw::Widget> view;
        glw::Widget* stackContent = nullptr;
        if (const auto* layout = item.layout()) {
            if (layout->kind == LayoutKind::Splitter) {
                auto split = std::make_unique<FormSplitter>(*layout, [&](const FormItem& pane) {
                    return createItem(pane, dispatch, inDock, titleMenu);
                });
                split->setOnResized([fireEvent] { fireEvent("Resized", {}); });
                view = std::move(split);
            } else if (layout->kind == LayoutKind::Tabs) {
                auto tabs = std::make_unique<FormTabView>(*layout, [&](const FormItem& page) {
                    return createItem(page, dispatch, inDock, titleMenu);
                });
                tabs->setTabBarVisible(layout->showTabs);
                tabs->setOnUserTabChanged([fireEvent](std::string key) { fireEvent("Active Tab Changed", {std::move(key)}); });
                view = std::move(tabs);
            } else if (layout->panelExpanded) {
                auto panel = std::make_unique<glw::CollapsiblePanel>(glw::CollapsiblePanel::Props{
                    .title = glw::LocalizedText(item.title), .expanded = *layout->panelExpanded,
                    .onToggled = [fireEvent](bool expanded) { fireEvent("Toggled", {expanded}); }});
                auto body = std::make_unique<glw::Widget>();
                body->setStretch(1);
                buildFormLayout(*body, *layout, dispatch, titleMenu, inDock);
                panel->addContent(std::move(body));
                view = std::move(panel);
            } else {
                view = std::make_unique<glw::Widget>();
                view->setStretch(1);
                stackContent = buildFormLayout(*view, *layout, dispatch, titleMenu, inDock);
                if (layout->groupBox) view = std::make_unique<FormGroupBox>(item.title, std::move(view), layout->showTitle);
            }
        } else {
            const auto& type = findControl(standardControls(), item.control()->type);
            const auto source = item.control()->properties["source"].asString();
            if (designProject_ && item.control()->type == "UserControl") {
                if (source.starts_with("form:"))
                    view = std::make_unique<FormView>(*designProject_, source.substr(5), designDepth_ + 1, designPlugins_);
                else if (designPlugins_ && source.starts_with("plugin:")) {
                    const auto& child = designPlugins_->preview(source);
                    view = std::make_unique<FormView>(child, child.startup, designDepth_ + 1, designPlugins_);
                }
                if (view) {
                    view->setVisible(item.placement.visible);
                    return view;
                }
            }
            FormEvent handler = designProject_ ? FormEvent{} : FormEvent(fireEvent);
            const auto* project = designProject_ ? designProject_ : project_.get();
            std::optional<FormItem> styled;
            if (project && !item.control()->textStyle.empty()) styled = project->styled(item);
            const auto row = bindings_->item.lock();
            if (row) {
                if (row->edits.contains(item.id)) {
                    if (!styled) styled = item;
                    row->restore(*styled);
                }
                if (!item.control()->properties["echoMode"].asInt() && type.type != "TextEdit") {
                    handler = [weak = bindings_->item, id = item.id, kind = item.control()->type, fireEvent]
                              (std::string_view event, std::vector<fg::Value> args) {
                        if (auto entry = weak.lock(); entry && !args.empty())
                            entry->remember(id, kind, event, args.front());
                        fireEvent(event, std::move(args));
                    };
                }
            }
            const auto& display = styled ? *styled : item;
            view = type.createWithActions ? type.createWithActions(display, handler, actions_) : type.create(display, handler);
            if (item.control()->type == "TextEdit") {
                if (row) controls::ItemContext::trackEditor(*view, row, item.id);
                const auto name = item.control()->properties["scrollGroup"].asString();
                if (!name.empty()) {
                    auto& group = scrollGroups_[name];
                    if (!group) group = std::make_shared<glw::TextEdit::ScrollGroup>();
                    static_cast<glw::TextEdit&>(*view).setScrollGroup(group);
                }
            }
            if (designProject_) {
                if (auto* chart = dynamic_cast<glw::Chart*>(view.get())) chart->setAnimated(false);
            }
            if (auto* host = dynamic_cast<controls::ItemHost*>(view.get()); host && !designProject_) {
                host->createItemForm = [this, fireEvent](const controls::Item& entry, bool measureOnly) -> std::unique_ptr<glw::Widget> {
                    const auto nestedId = entry->source.substr(5);
                    auto send = [weak = std::weak_ptr(entry), fireEvent](std::string message) {
                        if (auto item = weak.lock()) {
                            if (item->column.empty()) fireEvent("Item Message", {item->key, std::move(message)});
                            else fireEvent("Cell Message", {item->row.load(), item->column, std::move(message)});
                        }
                    };
                    try {
                        if (measureOnly) return formThumbnail(*project_, nestedId, &run_->pluginForms);
                        return std::make_unique<FormView>(project_->resolve(entry->source), path_, plugins_, post_, nullptr,
                            std::function<void(int)>{}, app_, ancestors_, true, std::move(send), project_, nestedId,
                            run_, nullptr, entry);
                    } catch (const std::exception& e) {
                        // A dynamically chosen template may lead back to an ancestor.
                        return std::make_unique<glw::Label>(glw::LocalizedText(e.what()));
                    }
                };
            }
            if (!designProject_ && item.control()->type == "UserControl") {
                auto& slot = static_cast<controls::ComponentView&>(*view);
                auto nested = project_;
                std::string filename = path_, id;
                if (project_ && source.starts_with("form:")) {
                    id = source.substr(5);
                } else {
                    filename = fg::file::utf8(resolveForm(run_->pluginForms, path_, source));
                    nested = std::make_shared<FormProject>(source.starts_with("plugin:") ? run_->pluginForms.load(source)
                                                                                       : FormProject::load(filename, standardControls()));
                    id = nested->startup;
                }
                auto child = std::make_unique<FormView>(nested->forms.at(id), filename, plugins_, post_, nullptr,
                    [fireEvent](int code) { fireEvent("Exited", {code}); }, app_, ancestors_, true,
                    [fireEvent](std::string text) { fireEvent("Message", {std::move(text)}); }, nested, id,
                    nested == project_ ? run_ : nullptr);
                const auto prefix = formKey(id_, item.id) + ".";
                if (std::ranges::any_of(run_->events, [&](const std::string& key) {
                        return key.starts_with(prefix) && key.find('.', prefix.size()) != key.npos;
                    })) {
                    child->parentEvent_ = [this, alive = std::weak_ptr(alive_), prefix, local = nested == project_,
                                           sender = child.get()](const std::string& name, const std::vector<fg::Value>& values) {
                        if (alive.expired()) return;
                        const auto key = prefix + name;
                        if (!run_->events.contains(key)) return;
                        auto args = values;
                        if (local) {
                            const auto id = formKey(sender->id_, name.substr(0, name.find('.')));
                            const auto source = sender->bindings_->controls.find(id);
                            if (source == sender->bindings_->controls.end()) return;
                            args.push_back(source->second);
                        }
                        executor_->postEvent(key, std::move(args), bindings_);
                    };
                }
                slot.send = [child = child.get()](std::string message) { child->fire("Form.Message", {std::move(message)}); };
                slot.add(std::move(child));
            }
            for (const auto& id : item.control()->properties["contextActions"].items()) {
                const auto found = actions_.find(id.asString());
                if (found == actions_.end()) throw fg::ScriptError("Missing context menu action: " + id.asString());
                view->setHitTestVisible(true);
                contextMenus_[view.get()].push_back({.action = found->second});
            }
        }
        view->setVisible(item.placement.visible);
        if (!designProject_) attachItem(run_->runtime.registry(), item, *view, dispatch, *bindings_, formKey(id_, item.id),
                                        fireEvent, stackContent);
        return view;
    }

    glw::Widget* buildFormLayout(glw::Widget& owner, const FormLayout& layout, const UiDispatch& dispatch,
                         const FormItem* titleMenu, bool inDock) {
        // A layout owns its default group, even when cells are wrapped in grid slots.
        // Explicit names link buttons across layouts within this form instance.
        std::shared_ptr<glw::RadioGroup> local;
        const auto create = [&](const FormItem& item) {
            auto view = createItem(item, dispatch, inDock, titleMenu);
            if (auto* radio = dynamic_cast<glw::RadioButton*>(view.get())) {
                const auto name = item.control()->properties["group"].asString();
                auto& group = name.empty() ? local : radioGroups_[name];
                if (!group) group = std::make_shared<glw::RadioGroup>();
                radio->setGroup(group);
            }
            return view;
        };
        const bool docking = hasDockPanels(layout);
        if (!docking && !layout.scroll) {
            buildLayout(owner, layout, create);
            return &owner;
        }
        std::unique_ptr<glw::Widget> center = std::make_unique<glw::Widget>();
        buildLayout(*center, layout, create);
        auto* contentHost = center.get();
        if (layout.scroll) center = makeScrollArea(*layout.scroll, std::move(center));
        if (!docking) {
            owner.add(std::move(center));
            return contentHost;
        }
        auto area = std::make_unique<FormDockArea>();
        area->setCenter(std::move(center));
        for (const auto& dock : layout.docks) {
            auto content = std::make_unique<ContextDock>(*area, dock.id);
            content->preview = [this](glw::Widget& owner, glw::MouseEvent& event) { contextMenu(owner, event); };
            buildFormLayout(*content, *dock.layout(), dispatch, titleMenu, true);
            if (!designProject_) attachItem(run_->runtime.registry(), dock, *content, dispatch, *bindings_, formKey(id_, dock.id));
            area->addDock(dock, std::move(content));
        }
        for (const auto& item : layout.items)
            if (toolbarSide(item)) area->addDock(item, create(item));
        if (inDock) owner.add(frameNestedDockArea(std::move(area)));
        else owner.add(std::move(area));
        return contentHost;
    }

    void fire(const std::string& event, std::vector<fg::Value> args = {}) {
        const auto key = formKey(id_, event);
        if (run_->events.contains(key)) executor_->postEvent(key, std::move(args), bindings_);
    }
    std::function<void(const std::string&, const std::vector<fg::Value>&)> parentEvent_;
    std::shared_ptr<ProjectRun> run_;
    std::string id_;
    UiDispatch post_;
    glw::Application* app_;
    std::string path_, plugins_;
    Ancestors ancestors_;
    std::shared_ptr<const FormProject> project_;
    const FormProject* designProject_ = nullptr;
    const PluginForms* designPlugins_ = nullptr;
    int designDepth_ = 0;
    bool opened_ = false;
    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
    std::shared_ptr<FormUpdates> updates_ = std::make_shared<FormUpdates>();
    std::shared_ptr<FormBindings> bindings_ = std::make_shared<FormBindings>();
    FormActions actions_;
    std::map<std::string, std::shared_ptr<glw::TextEdit::ScrollGroup>> scrollGroups_;
    glw::UiRoot* shortcutRoot_ = nullptr;
    std::map<glw::Widget*, std::vector<glw::MenuItem>> contextMenus_;
    std::string notification_;
    glw::Timer notificationTimer_;
    std::map<std::string, std::shared_ptr<glw::RadioGroup>> radioGroups_;
    std::unique_ptr<glw::MenuBar> titleMenu_;
    std::vector<std::string> autoStartTimers_;
    std::shared_ptr<fg::AsyncExecutor> executor_;
};

}

std::unique_ptr<glw::Widget> formThumbnail(const FormProject& project, const std::string& id, const PluginForms* plugins) {
    return std::make_unique<FormView>(project, id, 1, plugins);
}

std::unique_ptr<glw::Widget> makeFormView(const Form& form, const std::string& path, const std::string& plugins, UiDispatch dispatch,
                                        std::weak_ptr<fg::AsyncExecutor>* debugTarget, std::function<void(int)> onExit) {
    auto project = std::make_shared<FormProject>();
    project->startup = project->add(form);
    auto view = std::make_unique<FormView>(project->forms.at(project->startup), path, plugins, dispatch, nullptr, std::move(onExit),
        nullptr, Ancestors{}, false, std::function<void(std::string)>{}, project, project->startup);
    if (debugTarget) *debugTarget = view->executor();
    return view;
}

static void checkNested(const FormProject& project, const std::string& path, const std::string& plugins, Ancestors parents) {
    parents = ancestry(std::move(parents), path);
    fg::Runtime runtime;
    const auto packages = fg::extensions::applicationPackages(plugins, project.logic);
    auto errors = configureRuntime(runtime, path, plugins, packages);
    const PluginForms controls(runtime, packages);
    compileApplication(runtime, project, errors, controls);
    for (const auto& [id, form] : project.forms) {
        form.forEachControl([&](const FormItem& item) {
            if (item.control()->type != "UserControl") return;
            const auto source = item.control()->properties["source"].asString();
            if (source.starts_with("form:")) return;
            const auto filename = fg::file::utf8(resolveForm(controls, path, source));
            auto child = source.starts_with("plugin:") ? controls.load(source) : FormProject::load(filename, standardControls());
            checkNested(child, filename, plugins, parents);
        });
    }
}

void checkProject(const FormProject& project, const std::string& path, const std::string& plugins) {
    project.validate();
    checkNested(project, path, plugins, {});
}

void checkForm(const Form& form, const std::string& path, const std::string& plugins) {
    FormProject project;
    project.startup = project.add(form);
    checkNested(project, path, plugins, {});
}

glw::Window& openFormWindow(glw::Application& app, const std::string& path, const std::string& plugins,
                           std::function<void(int)> onExit) {
    auto project = std::make_shared<FormProject>(FormProject::load(path, standardControls()));
    const auto& form = project->forms.at(project->startup);
    return openProjectWindow(app, {.title = glw::LocalizedText(form.logic.name)}, project, project->startup, path, plugins, nullptr, std::move(onExit));
}

glw::Window& openFormWindow(glw::Application& app, const glw::WindowOptions& options, const Form& form,
                           const std::string& path, const std::string& plugins,
                           std::weak_ptr<fg::AsyncExecutor>* debugTarget, std::function<void(int)> onExit) {
    auto project = std::make_shared<FormProject>();
    project->startup = project->add(form);
    return openProjectWindow(app, options, project, project->startup, path, plugins, debugTarget, std::move(onExit));
}

std::unique_ptr<glw::Widget> makeProjectView(std::shared_ptr<const FormProject> project, const std::string& path,
                                             const std::string& plugins, UiDispatch post, std::weak_ptr<fg::AsyncExecutor>* target) {
    project->validate();
    auto view = std::make_unique<FormView>(project->forms.at(project->startup), path, plugins, post, nullptr,
        std::function<void(int)>{}, nullptr, Ancestors{}, false, std::function<void(std::string)>{}, project, project->startup);
    if (target) *target = view->executor();
    return view;
}

glw::Window& openProjectWindow(glw::Application& app, const glw::WindowOptions& options, std::shared_ptr<const FormProject> project,
                              const std::string& id, const std::string& path, const std::string& plugins,
                              std::weak_ptr<fg::AsyncExecutor>* debugTarget, std::function<void(int)> onExit,
                              std::shared_ptr<FormWindows> windows) {
    project->validate();
    const auto& form = project->forms.at(id);
    if (!windows) windows = std::make_shared<FormWindows>();
    windows->ended = std::move(onExit);
    auto view = std::make_unique<FormView>(form, path, plugins, [&app](auto action) { app.post(std::move(action)); },
        form.titleBarMenu(), std::function<void(int)>{}, &app, Ancestors{}, false, std::function<void(std::string)>{}, project, id, nullptr, windows);
    if (debugTarget) *debugTarget = view->executor();
    auto titleMenu = view->takeTitleMenu();
    const auto settings = formWindowOptions(app, form, options);
    auto* main = view.get();
    auto& window = app.openWindow(settings, std::move(view));
    main->trackWindow(window);
    if (titleMenu) window.setMenuBar(std::move(titleMenu));
    return window;
}
}
