// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: GPL-3.0-only
#include "MessageTables.hpp"
#include "Catalogs.hpp"
#include <FlowGraph/Translations.hpp>
#include <FlowGraphGLEditor/Icons.hpp>
#include <FlowGraphGLEditor/Studio.hpp>
#include <GLWidgets/Widgets/Action.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/Docking.hpp>
#include <GLWidgets/Widgets/DockingHost.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/MajorTabs.hpp>
#include <GLWidgets/Widgets/WindowFrame.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/TableView.hpp>
#include <GLWidgets/Widgets/ToolBar.hpp>

#include <algorithm>
#include <chrono>
#include <deque>
#include <filesystem>
#include <iostream>
#include <random>
#include <thread>

namespace msgapp {
namespace {
using namespace std::chrono_literals;
using glw::tr;
using fged::gl::Studio;

std::shared_ptr<glw::Action> command(glw::LocalizedText text, const char* icon, std::function<void()> callback) {
    auto action = std::make_shared<glw::Action>(std::move(text), std::move(callback));
    action->setIcon(fged::gl::studioIcon(icon));
    return action;
}

class Table final : public glw::TableModel {
public:
    fg::Script script;
    std::string path;
    std::unique_ptr<ScriptRun> run;
    size_t processed = 0, failed = 0, produced = 0;
    std::string error;
    std::deque<std::string> log;

    std::string replace(fg::Runtime& rt, const fg::Script& candidate) {
        if (std::string why = whyNotUsable(candidate, rt.registry()); !why.empty()) return why;
        auto program = rt.compile(candidate);
        if (!program->ok())
            for (const auto& d : program->diagnostics)
                if (d.severity == fg::Diagnostic::Severity::Error) return d.message;
        auto fresh = std::make_unique<ScriptRun>(rt, program);
        script = candidate;
        run = std::move(fresh);
        columns_ = run->declared();
        rows_.clear();
        processed = failed = produced = 0;
        error.clear();
        log.clear();
        notifyReset();
        return {};
    }
    bool drain() {
        auto update = run->takeUpdate();
        if (update.empty()) return false;
        processed += update.processed;
        failed += update.failed;
        produced += update.rows.size();
        error = std::move(update.firstError);
        for (auto& line : update.log) log.push_back(std::move(line));
        while (log.size() > kMaxLog) log.pop_front();
        if (!update.rows.empty()) {
            const size_t first = rows_.size();
            for (auto& row : update.rows) rows_.push_back(std::move(row));
            notifyRowsInserted(first, rows_.size() - first);
            constexpr size_t limit = 5000;
            if (rows_.size() > limit) {
                const size_t removed = rows_.size() - limit;
                rows_.erase(rows_.begin(), rows_.begin() + removed);
                notifyRowsRemoved(0, removed);
            }
        }
        return true;
    }
    size_t rowCount() const override { return rows_.size(); }
    size_t columnCount() const override { return columns_.size(); }
    glw::LocalizedText header(size_t c) const override { return glw::LocalizedText(columns_.at(c)); }
    std::string text(size_t row, size_t column) const {
        for (const auto& [name, value] : rows_.at(row).cells) {
            if (name != columns_.at(column)) continue;
            if (auto p = std::get_if<std::string>(&value)) return *p;
            if (auto p = std::get_if<int64_t>(&value)) return std::to_string(*p);
            if (auto p = std::get_if<double>(&value)) return fg::Value(*p).toString();
            if (auto p = std::get_if<bool>(&value)) return *p ? "true" : "false";
        }
        return {};
    }
private:
    std::vector<std::string> columns_;
    std::deque<Row> rows_;
};

// A document can travel to a new native window when its major tab is torn off.
class Page final : public glw::MajorTabPage {
public:
    explicit Page(std::function<void(glw::Window&)> attached) : attached_(std::move(attached)) {
        setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical));
    }
    glw::Window* window() const { return root() ? dynamic_cast<glw::Window*>(root()->host()) : nullptr; }
    glw::MajorTabs& tabs() const { return static_cast<glw::MajorTabs&>(*parent()); }
    std::size_t index() const {
        auto& group = tabs();
        for (std::size_t i = 0; i < group.count(); ++i)
            if (group.content(i) == this) return i;
        return group.count();
    }
private:
    void onRootChanged() override { if (auto* w = window()) attached_(*w); }
    std::function<void(glw::Window&)> attached_;
};

class Host {
public:
    Host(glw::Application& app, fg::Runtime& runtime) : app_(app), rt_(runtime) {
        options_.applicationName = "Message Tables";
        options_.settingsName = "Message Tables Editor";
        app_.translator().loadCatalog(persianHostTexts);
        fged::gl::applyStudioPreferences(app_, options_);
        auto dock = std::make_unique<glw::DockArea>();
        dock_ = dock.get();
        dock->setStretch(1);
        dock->setOnPanelClosed([this](glw::DockPanel panel) {
            const auto id = panel.id;
            if (id != editing_) {
                tables_.erase(id);
                return;
            }
            // Keep the table and its executor alive until the editor's Save/Discard/Cancel is resolved.
            dock_->addPanel(std::move(panel), nullptr);
            editor_->whenSaved([this, id] {
                app_.post([this, id] {
                    if (editing_ == id) dismissEditor();
                    dock_->removePanel(id);
                    tables_.erase(id);
                });
            });
        });
        auto page = makePage();
        tablesPage_ = page.get();
        auto bar = std::make_unique<glw::ToolBar>();
        auto newTable = command(tr("New Table"), "add", [this] { addTable(); });
        bar->addAction(newTable, true);
        pause_ = command(tr("Pause Messages"), "interrupt", [this] {
            if (paused_) generate(); else source_.stop();
            paused_ = !paused_;
            pause_->setText(paused_ ? tr("Resume Messages") : tr("Pause Messages"));
            pause_->setIcon(fged::gl::studioIcon(paused_ ? "continue" : "interrupt"));
        });
        pause_->setCheckable(true);
        bar->addAction(pause_, true);
        bar->addSeparator();
        count_ = &bar->addWidget(std::make_unique<glw::Label>(tr("{n} messages received").arg("n", 0)));
        dock->addToolBar("hostToolbar", tr("Messages Toolbar"), std::move(bar));
        page->add(std::move(dock));
        auto tabs = std::make_unique<glw::MajorTabs>();
        auto quitAction = command(tr("Quit"), "exit", [this] { if (editor_) editor_->whenSaved([this] { app_.quit(); }); else app_.quit(); });
        tabs->setApplicationMenus({{.text = tr("&Application"), .items = {
            {.action = newTable}, {.action = pause_}, glw::MenuItem::separatorItem(), {.action = quitAction}
        }}});
        tabs->setOnCloseRequested([this](glw::MajorTabs&, std::size_t) { requestEditorClose(); });
        tabs->addTab(tr("Message Tables"), std::move(page), false);
        auto strip = tabs->makeStrip();
        auto& window = app.openWindow({.title = tr("Message Tables"), .size = {1280, 760}}, std::move(tabs));
        window.frame()->titleBar().setCenter(std::move(strip));
        auto quit = [this] {
            if (editor_ && !editing_.empty()) editor_->whenSaved([this] { app_.quit(); });
            else app_.quit();
            return false;
        };
        app_.setOnQuitRequested(quit);
        generate();
        poll_.start(*app_.context().scheduler, 40ms, [this] { poll(); }, true);
    }
    std::string addTable() {
        const int n = ++nextTable_;
        const std::string id = "table" + std::to_string(n);
        auto& table = tables_[id];
        table.title = "Table " + std::to_string(n);
        table.data = std::make_shared<Table>();
        auto panel = std::make_unique<glw::Widget>();
        panel->setPadding(glw::Insets::all(6));
        panel->setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical, 4.0f));
        auto bar = std::make_unique<glw::ToolBar>();
        bar->addAction(command(tr("Load Script"), "open", [this, id] { fileDialog(id, false); }), true);
        bar->addAction(command(tr("Edit Script"), "configure", [this, id] { edit(id); }), true);
        bar->addAction(command(tr("Save Script"), "save", [this, id] { fileDialog(id, true); }), true);
        auto view = std::make_unique<glw::TableView>();
        view->setModel(table.data);
        view->setDelegate(std::make_unique<glw::TableTextDelegate>([data = table.data](size_t r, size_t c) {
            return glw::LocalizedText(data->text(r, c));
        }));
        view->setStretch(1);
        table.view = &panel->add(std::move(view));
        table.status = &panel->add(std::make_unique<glw::Label>());
        auto tableArea = std::make_unique<glw::DockArea>();
        tableArea->setCenter(std::move(panel));
        tableArea->addToolBar(id + ".toolbar", tr("Table {n} Toolbar").arg("n", n), std::move(bar));
        dock_->addPanel({.id = id, .title = tr("Table {n}").arg("n", n), .content = std::move(tableArea)},
            dock_->tabsOf("hostToolbar"), glw::DockSide::Bottom, 0.95f);
        replace(id, makeDefaultScript());
        return id;
    }

    bool load(const std::string& id, const std::string& path) {
        auto loaded = rt_.loadScript(path);
        std::string error = loaded.error;
        if (error.empty()) error = replace(id, loaded.script, true);
        if (!error.empty()) { warn(error); return false; }
        tables_.at(id).data->path = path;
        return true;
    }
    void screenshot(const std::string& path, const std::string& id) {
        picture_.start(*app_.context().scheduler, 2500ms, [this, path, id] {
            tablesPage_->window()->saveImage(path, [this, path, id](const std::string& error) {
                if (!error.empty()) { std::cerr << error << '\n'; app_.quit(1); return; }
                app_.post([this, path, id] {
                    edit(id);
                    picture_.start(*app_.context().scheduler, 1s, [this, path] {
                        editor_->window().saveImage(path + ".editor.png", [this](const std::string& why) {
                            if (!why.empty()) std::cerr << why << '\n';
                            app_.quit(why.empty() ? 0 : 1);
                        });
                    });
                });
            });
        });
    }
private:
    struct Panel {
        std::string title;
        std::shared_ptr<Table> data;
        glw::TableView* view = nullptr;
        glw::Label* status = nullptr;
    };
    void warn(const std::string& error) { glw::showMessage(*dock_, tr("Message Tables"), glw::LocalizedText(error), {tr("Close")}); }
    void generate() {
        source_.start(*app_.context().scheduler, 500ms, [this] {
            static constexpr const char* samples[]{"INFO request completed", "INFO user logged in", "WARN slow query", "ERROR connection lost"};
            auto msg = std::make_shared<Message>(Message{samples[std::uniform_int_distribution<int>(0, 3)(rng_)], ++received_});
            history_.push_back(msg);
            if (history_.size() > 10000) history_.pop_front();
            for (auto& [id, panel] : tables_) panel.data->run->post(msg);
            count_->setText(tr("{n} messages received").arg("n", received_));
        }, true);
    }
    std::string replace(const std::string& id, const fg::Script& script, bool loaded = false) {
        auto& panel = tables_.at(id);
        auto& data = *panel.data;
        const bool attached = editing_ == id && editor_ && editor_->isAttached();
        auto error = data.replace(rt_, script);
        if (!error.empty()) return error;
        if (loaded && editing_ == id) editor_->document().setScript(script, panel.title);
        if (editing_ == id && editor_) editor_->refreshProfileTarget();
        if (attached) editor_->attach(data.run->executor());
        for (const auto& message : history_) data.run->post(message);
        panel.status->setText(glw::LocalizedText(data.script.name));
        panel.status->setToolTip(glw::LocalizedText{});
        return {};
    }
    void poll() {
        for (auto& [id, panel] : tables_) {
            auto& list = panel.view->list();
            const bool atEnd = list.offset() >= list.maximumOffset() - 2;
            auto& data = *panel.data;
            if (!data.drain()) continue;
            if (atEnd) list.setOffset(list.maximumOffset());
            auto status = tr("{script} · {rows} rows · {count} messages handled").arg("script", data.script.name)
                .arg("rows", data.produced).arg("count", data.processed);
            if (data.failed) status = tr("{status} · {failed} failed · {error}").arg("status", app_.translator().resolve(status))
                .arg("failed", data.failed).arg("error", data.error);
            panel.status->setText(std::move(status));
            if (!data.log.empty()) {
                std::string lines;
                for (const auto& line : data.log) lines += line + "\n";
                panel.status->setToolTip(glw::LocalizedText(std::move(lines)));
            }
        }
    }
    std::unique_ptr<Page> makePage() {
        return std::make_unique<Page>([this](glw::Window& window) {
            window.setOnCloseRequested([this, &window] {
                if (tablesPage_->window() == &window) {
                    if (editor_) editor_->whenSaved([this] { app_.quit(); });
                    else app_.quit();
                } else requestEditorClose();
                return false;
            });
        });
    }
    void requestEditorClose() {
        if (editor_) editor_->whenSaved([this] { queueEditorClose(); });
    }
    void queueEditorClose() {
        app_.post([this] { if (editor_) dismissEditor(); });
    }
    void dismissEditor() {
        auto& tabs = editorPage_->tabs();
        auto* window = editorPage_->window();
        editor_->detach();
        editor_.reset();
        tabs.removeTab(editorPage_->index());
        editorPage_ = nullptr;
        editing_.clear();
        if (!tabs.count()) window->close();
    }
    void edit(const std::string& id) {
        auto show = [this, id] {
            if (!tables_.contains(id)) return;
            if (!editor_) {
                auto page = makePage();
                editorPage_ = page.get();
                tablesPage_->tabs().addTab(tr("Script Editor"), std::move(page));
                auto options = options_;
                options.embedded = fged::gl::EmbeddedHost{
                    [this](const fg::Script& script) { return replace(editing_, script); },
                    [this]() -> std::shared_ptr<fg::AsyncExecutor> {
                        auto table = tables_.find(editing_);
                        return table == tables_.end() ? nullptr : table->second.data->run->executor();
                    },
                    [this] { queueEditorClose(); },
                    [](const std::string& language, fg::Translations& nodes) {
                        if (language == "fa") nodes.loadJson(persianNodeTexts);
                    }, editorPage_
                };
                editor_ = std::make_unique<Studio>(app_, rt_, std::move(options));
            }
            if (editing_ != id) {
                editor_->detach();
                editing_ = id;
                const auto& panel = tables_.at(id);
                editor_->document().setScript(panel.data->script, panel.title);
            }
            editor_->refreshProfileTarget();
            editorPage_->tabs().setActive(editorPage_->index());
            app_.docking().raiseWindow(editor_->window().ui());
        };
        if (editor_ && !editing_.empty() && editing_ != id) editor_->whenSaved(std::move(show));
        else show();
    }
    void fileDialog(const std::string& id, bool save) {
        auto& panel = tables_.at(id);
        app_.showFileDialog({.kind = save ? glw::platform::FileDialogKind::Save : glw::platform::FileDialogKind::Open,
                             .location = panel.data->path, .filters = {{"FlowGraph scripts", "flow"}}},
            [this, id, save](glw::platform::FileDialogResult result) {
                if (!tables_.contains(id)) return;
                if (result.failed()) { warn(result.error); return; }
                if (result.files.empty()) return;
                std::string path = result.files.front();
                if (save) {
                    if (std::filesystem::path(std::u8string(path.begin(), path.end())).extension().empty()) path += ".flow";
                    auto& data = *tables_.at(id).data;
                    try { data.script.save(path); data.path = path; }
                    catch (const std::exception& e) { warn(e.what()); }
                } else {
                    auto open = [this, id, path] { if (tables_.contains(id)) load(id, path); };
                    if (editing_ == id) editor_->whenSaved(std::move(open));
                    else open();
                }
            }, tablesPage_->window());
    }
    glw::Application& app_;
    fg::Runtime& rt_;
    Page* tablesPage_ = nullptr;
    Page* editorPage_ = nullptr;
    glw::DockArea* dock_ = nullptr;
    glw::Label* count_ = nullptr;
    std::map<std::string, Panel> tables_;
    std::deque<MessagePtr> history_;
    std::string editing_;
    std::unique_ptr<Studio> editor_;
    fged::gl::StudioOptions options_;
    std::shared_ptr<glw::Action> pause_;
    std::mt19937 rng_{std::random_device{}()};
    glw::Timer source_, poll_, picture_;
    int nextTable_ = 0, received_ = 0;
    bool paused_ = false;
};
} // namespace

int showMessageTables(glw::Application& app, fg::Runtime& runtime, const std::string& path, const std::string& screenshot) {
    Host host(app, runtime);
    const auto first = host.addTable();
    if (!path.empty() && !host.load(first, path) && !screenshot.empty()) return 1;
    if (!screenshot.empty()) host.screenshot(screenshot, first);
    return app.run();
}

int testMessageTables(fg::Runtime& runtime) {
    Table table;
    for (const auto& script : {makeDefaultScript(), makeListScript(), makeCounterScript()}) {
        if (!table.replace(runtime, script).empty()) return 1;
        for (int i = 1; i <= 3; ++i) table.run->post(std::make_shared<Message>(Message{"sample", i}));
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (table.run->pending() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(1ms);
        table.drain();
        if (table.failed || table.processed != 3) return 1;
        if (script.name == "Table") { if (table.rowCount() || table.columnCount()) return 1; }
        else if (table.rowCount() != 3 || table.columnCount() != 2 || table.text(2, 0) != "3" ||
                 table.text(2, 1) != (script.name == "List" ? "sample" : "3")) return 1;
    }
    fg::Script invalid;
    return !table.replace(runtime, invalid).empty() && table.rowCount() == 3 ? 0 : 1;
}
} // namespace msgapp
