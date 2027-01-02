// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: GPL-3.0-only
#include <FlowGraphGLEditor/Studio.hpp>

#include "Graph/GraphView.hpp"
#include "Icons.hpp"
#include "NodeTexts.hpp"
#include "Language.hpp"
#include "Panels/DebugPanel.hpp"
#include "Panels/ProfilerPanel.hpp"
#include "Panels/DetailsPanel.hpp"
#include "Panels/InfoPanels.hpp"
#include "Panels/LaunchDialog.hpp"
#include "Panels/MyScriptPanel.hpp"

#include <FlowGraph/Vm.hpp>
#include <FlowGraphEditorCore/RunSession.hpp>

#include <GLWidgets/Platform/Platform.hpp>
#include <GLWidgets/Widgets/Action.hpp>
#include <GLWidgets/Widgets/Application.hpp>
#include <GLWidgets/Widgets/Declarative.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/Docking.hpp>
#include <GLWidgets/Widgets/DockingHost.hpp>
#include <GLWidgets/Widgets/MenuBar.hpp>
#include <GLWidgets/Widgets/MajorTabs.hpp>
#include <GLWidgets/Widgets/Settings.hpp>
#include <FlowGraphEditorCore/Launches.hpp>
#include <FlowGraph/StandardApp.hpp>
#include <GLWidgets/Widgets/ToolBar.hpp>
#include <GLWidgets/Widgets/ComboBox.hpp>
#include <GLWidgets/Widgets/StatusBar.hpp>
#include <GLWidgets/Widgets/TabView.hpp>
#include <GLWidgets/Widgets/TextEdit.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace fged::gl {

namespace {

namespace ui = glw::ui;
using glw::tr;
using namespace std::chrono_literals;

constexpr std::size_t recentLimit = 10;

// The color schemes and the styles, as the preferences name them ("system": the colors follow the system's).
constexpr std::array<std::pair<std::string_view, glw::ColorScheme>, 7> schemes{{{"dark", glw::ColorScheme::Dark},
                                                                                {"light", glw::ColorScheme::Light},
                                                                                {"dusk", glw::ColorScheme::Dusk},
                                                                                {"sand", glw::ColorScheme::Sand},
                                                                                {"turquoise", glw::ColorScheme::Turquoise},
                                                                                {"celadon", glw::ColorScheme::Celadon},
                                                                                {"midnight", glw::ColorScheme::Midnight}}};
constexpr std::array<std::pair<std::string_view, glw::ThemeStyle>, 7> styles{{{"studio", glw::ThemeStyle::Studio},
                                                                              {"fluid", glw::ThemeStyle::Fluid},
                                                                              {"plain", glw::ThemeStyle::Plain},
                                                                              {"plastic", glw::ThemeStyle::Plastic},
                                                                              {"metal", glw::ThemeStyle::Metal},
                                                                              {"solid", glw::ThemeStyle::Solid},
                                                                              {"glass", glw::ThemeStyle::Glass}}};

glw::LocalizedText schemeTitle(glw::ColorScheme scheme) {
    switch (scheme) {
    case glw::ColorScheme::Dark: return tr("Dark");
    case glw::ColorScheme::Light: return tr("Light");
    case glw::ColorScheme::Dusk: return tr("Dusk");
    case glw::ColorScheme::Sand: return tr("Sand");
    case glw::ColorScheme::Turquoise: return tr("Turquoise");
    case glw::ColorScheme::Celadon: return tr("Celadon");
    case glw::ColorScheme::Midnight: return tr("Midnight");
    }
    return {};
}

glw::LocalizedText styleTitle(glw::ThemeStyle style) {
    switch (style) {
    case glw::ThemeStyle::Studio: return tr("Studio");
    case glw::ThemeStyle::Fluid: return tr("Fluid");
    case glw::ThemeStyle::Plain: return tr("Plain");
    case glw::ThemeStyle::Plastic: return tr("Plastic");
    case glw::ThemeStyle::Metal: return tr("Metal");
    case glw::ThemeStyle::Solid: return tr("Solid");
    case glw::ThemeStyle::Glass: return tr("Glass");
    }
    return {};
}

// A panel's content a little inside its stack, as the other panels' are (their padding): what fills all it is given (a
// graph, a log) shows on the stack's body - in the styles of reliefs its slab - not over it.
std::unique_ptr<glw::Widget> inset(std::unique_ptr<glw::Widget> content) {
    auto box = std::make_unique<glw::Widget>();
    box->setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical));
    box->setPadding(glw::Insets::all(6));
    content->setStretch(1);
    box->add(std::move(content));
    return box;
}

// The least room a panel keeps (its stack and the splitters around it keep it, however their handles are dragged): what
// its controls need to show.
constexpr glw::Size sidePanelLeast{220, 160};       // My Script, the Details
constexpr glw::Size debuggerLeast{220, 280};        // its call stack, its variables and its watches, each a few rows
constexpr glw::Size bottomPanelLeast{240, 90};      // the Output Log, the results

std::unique_ptr<glw::Widget> atLeast(std::unique_ptr<glw::Widget> panel, glw::Size least) {
    panel->setMinimumSize(least);
    return panel;
}

std::string fileName(const std::string& path) {
    const std::filesystem::path p(std::u8string(path.begin(), path.end()));
    const std::u8string name = p.filename().u8string();
    return {name.begin(), name.end()};
}

std::shared_ptr<glw::Action> action(glw::LocalizedText text, std::function<void()> fn, glw::Shortcut shortcut = {}) {
    auto a = std::make_shared<glw::Action>(std::move(text), std::move(fn));
    if (!shortcut.empty())
        a->setShortcut(shortcut);
    return a;
}

glw::Shortcut key(glw::platform::Key k, bool shift = false) {
    using glw::platform::KeyModifiers;
    return {k, shift ? glw::platform::shortcutModifier | KeyModifiers::Shift : glw::platform::shortcutModifier};
}

// What a run reports comes to the editor's thread through the application (Application::post), its buffers emptied by a
// timer of the application's scheduler. Nothing posted runs once it is gone.
class AppThread final : public core::UiThread {
public:
    explicit AppThread(glw::Application& app) : app_(app) {}
    ~AppThread() override { *alive_ = false; }

    void post(std::function<void()> fn) override {
        app_.post([alive = alive_, fn = std::move(fn)] {
            if (*alive)
                fn();
        });
    }
    void startRepeating(int intervalMs, std::function<void()> fn) override {
        if (glw::Scheduler* s = app_.context().scheduler)
            timer_.start(*s, std::chrono::milliseconds(intervalMs), std::move(fn), true);
    }
    void stopRepeating() override { timer_.stop(); }

private:
    glw::Application& app_;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
    glw::Timer timer_;
};

constexpr const char* graphPrefix = "graph:";      // the id of a graph's panel: graph:<name>

struct ToolPanel {
    const char* id;
    const char* title;
    const char* icon;
    glw::DockSide side;
};
constexpr ToolPanel tools[] = {
    {"toolbar", "Toolbar", "toolbar", glw::DockSide::Top},
    {"myScript", "My Script", "open-function", glw::DockSide::Start},
    {"details", "Details", "configure", glw::DockSide::End},
    {"debugger", "Debugger", "breakpoint-add", glw::DockSide::End},
    {"output", "Output Log", "output-log", glw::DockSide::Bottom},
    {"compileResults", "Compile Results", "compile-results", glw::DockSide::Bottom},
    {"findResults", "Find Results", "find", glw::DockSide::Bottom},
    {"profiler", "Script Profiler", "profiler", glw::DockSide::Bottom},
};

class StudioDockArea final : public glw::DockArea {
public:
    std::function<void()> onLayout;
protected:
    void arrangeContent(const glw::Rect& content) override {
        DockArea::arrangeContent(content);
        if (onLayout) onLayout();
    }
};

void applyTheme(glw::Application& app, const glw::Settings& settings, bool animated) {
    const auto style = glw::themeStyleNamed(settings.string("style")).value_or(glw::defaultThemeStyle);
    const std::string colors = settings.string("colors", "system");
    app.setFollowsSystemColors(colors == "system");
    auto scheme = app.systemPrefersDark().value_or(true) ? glw::ColorScheme::Dark : glw::ColorScheme::Light;
    if (const auto selection = std::ranges::find_if(schemes, [&](const auto& entry) { return entry.first == colors; });
        selection != schemes.end())
        scheme = selection->second;
    app.setTheme(glw::Theme::of(scheme, style), animated);
}

glw::Settings readSettings(glw::Application& app, const StudioOptions& options) {
    const auto folder = app.platform().preferencesFolder(options.organization, options.settingsName);
    glw::Settings settings;
    if (!folder.empty()) {
        settings.setPath(folder + "settings.json");
        settings.load();
    }
    return settings;
}

} // namespace

void applyStudioPreferences(glw::Application& app, const StudioOptions& options) {
    const auto settings = readSettings(app, options.sharedAppearance ? StudioOptions{} : options);
    applyTheme(app, settings, false);
    applyLanguage(app, settings.string("language", "system"));
}

struct Studio::Impl {
    glw::Application& app;
    fg::Runtime& rt;
    StudioOptions options;
    core::Document doc;
    core::Launches launches;                    // the script's launch configurations
    glw::Settings settings;
    std::optional<glw::Settings> sharedAppearance;
    AppThread uiThread;
    std::unique_ptr<core::RunSession> run;      // after the thread it posts to: gone before it

    glw::Window* window = nullptr;
    glw::Widget* page() const { return options.embedded ? options.embedded->page : nullptr; }
    glw::Window* currentWindow() const {
        if (auto* content = page())
            return content->root() ? dynamic_cast<glw::Window*>(content->root()->host()) : nullptr;
        return window;
    }
    glw::Size normalSize{1280, 760};
    bool maximized = false;                     // also the state to return to after leaving fullscreen
    glw::DockArea* area = nullptr;
    glw::DockTabs* documents = nullptr;         // the graphs: the panels of the dock area's center stack
    MyScriptPanel* myScript = nullptr;
    DetailsPanel* details = nullptr;
    CompileResultsPanel* compileResults = nullptr;
    FindPanel* find = nullptr;
    ProfilerPanel* profiler = nullptr;
    std::map<std::string, glw::DockPanel> hiddenPanels;
    std::map<std::string, std::shared_ptr<glw::Action>> panelActions;
    DebugPanel* debugger = nullptr;
    glw::Label* compileState = nullptr;         // the status bar's: how many errors and warnings
    glw::StatusBar* status = nullptr;
    glw::Label* runState = nullptr;
    bool restoringToolbar = true;
    glw::ComboBox* launchBox = nullptr;         // the toolbar's: the configuration Run starts
    int speedMs = 0;                            // the Debug menu's execution speed: a delay between two nodes
    glw::TextEdit* log = nullptr;               // the Output Log
    std::set<std::string> knownGraphs;          // the script's graphs when it was shown last (a rename: one gone, one new)
    std::map<std::string, GraphView*> views;    // the graphs open, by name (in the center stack, or docked or floated elsewhere)
    std::string currentGraphName;               // the one shown last
    // Views closed while the document tells its listeners (they among them): destroyed once that is over.
    std::vector<std::unique_ptr<glw::Widget>> closedViews;
    void closeGraph(const std::string& name) {
        if (std::unique_ptr<glw::Widget> view = area->removePanel(graphPrefix + name)) {
            closedViews.push_back(std::move(view));
            uiThread.post([this] { closedViews.clear(); });
        }
        views.erase(name);
    }

    std::shared_ptr<glw::Action> newAction, openAction, saveAction, saveAsAction, browserAction, quitAction, undoAction, redoAction;
    std::shared_ptr<glw::Action> cutAction, copyAction, pasteAction, duplicateAction, selectAllAction, snapAction;
    std::shared_ptr<glw::Action> findAction, findReferencesAction;
    std::shared_ptr<glw::Action> configureAction, collapseAction, fullScreenAction, frameSelectionAction, frameAllAction;
    glw::Timer graphActionsTimer;               // what the graph shown allows, looked at once its selection settles
    // The toolbar's Run, Pause and Continue in one button: what the run's state allows (the Debug menu has each)
    std::shared_ptr<glw::Action> runPauseAction;
    std::shared_ptr<glw::Action> runAction, pauseAction, stopAction, stepOverAction, stepIntoAction, stepOutAction, breakpointAction;
    bool closing = false;                       // asked whether to save, and it goes: the window may close now
    std::function<void()> closeWhenStopped;

    Impl(glw::Application& a, fg::Runtime& r, StudioOptions o) : app(a), rt(r), options(std::move(o)), doc(r), launches(r), uiThread(a) {}
    // The window's panels and graphs go first, while the document and the run they listen to are there (the application,
    // and its windows, outlive the studio).
    std::function<void()> saveEmbeddedLayout;
    ~Impl() {
        if (saveEmbeddedLayout) saveEmbeddedLayout();
        if (run && run->isAttached()) run->detach();
        graphActionsTimer.stop();               // (it reads the graphs, which go now)
        area = nullptr;
        if (auto* content = page()) {
            while (!content->children().empty())
                content->removeChild(*content->children().back());
        } else if (std::ranges::any_of(app.windows(), [this](const auto& open) { return open.get() == window; }))
            window->ui().setContent(nullptr);
        closedViews.clear();
    }

    // ---- preferences ----

    void loadSettings() {
        settings = readSettings(app, options);
        const auto& initial = options.initialLayout;
        if (!settings.contains("layout") && !initial.dockTree.empty()) {
            settings.setString("layout", initial.dockTree);
            if (!settings.contains("toolbarWidth")) settings.setNumber("toolbarWidth", initial.toolbarWidth);
            if (!settings.contains("toolbarHeight")) settings.setNumber("toolbarHeight", initial.toolbarHeight);
            if (!settings.contains("detailsClosed")) settings.setStrings("detailsClosed", initial.closedSections);
        }
        if (options.sharedAppearance) {
            auto shared = readSettings(app, {});
            if (shared.path() != settings.path()) sharedAppearance = std::move(shared);
        }
        applyTheme(app, appearance(), false);
    }

    const glw::Settings& appearance() const { return sharedAppearance ? *sharedAppearance : settings; }

    void saveAppearance(const std::string& key, const std::string& value) {
        auto& prefs = sharedAppearance ? *sharedAppearance : settings;
        if (sharedAppearance && !prefs.path().empty()) prefs.load();
        prefs.setString(key, value);
        if (!prefs.path().empty()) prefs.save();
    }

    // The texts in the language chosen (the system's at first); the nodes' too, and the plugins' as they are loaded.
    void applyLanguage() {
        const auto language = gl::applyLanguage(app, appearance().string("language", "system"));
        if (options.embedded && options.embedded->loadNodeTexts)
            options.embedded->loadNodeTexts(language, editableNodeTexts());
        loadPluginTexts(rt);
        doc.setBeforeCompile([this] { loadPluginTexts(rt); });
    }

    void saveSettings() {
        if (!settings.path().empty())
            settings.save();
    }

    // Where the panels are, kept when it changed.
    void saveLayout() {
        if (!area)
            return;
        const std::string layout = area->saveLayout();
        if (layout == settings.string("layout"))
            return;
        settings.setString("layout", layout);
        saveSettings();
    }

    // Retain the last visible placement even when the toolbar is closed before quitting.
    void rememberToolbar() {
        if (restoringToolbar || !area) return;
        auto* tabs = area->tabsOf("toolbar");
        if (!tabs) return;
        auto* bar = tabs->panelContent(*tabs->indexOf("toolbar"));
        settings.setNumber("toolbarWidth", bar->size().width);
        settings.setNumber("toolbarHeight", bar->size().height);
        const auto* owner = tabs->area();
        settings.setBoolean("toolbarFloating", owner->floating());
        if (!owner->floating()) return;
        if (const auto* root = owner->root()) {
            const auto position = app.docking().windowPosition(*root);
            settings.setString("toolbarFloatingLayout", owner->saveLayout());
            settings.setNumber("toolbarX", position.x);
            settings.setNumber("toolbarY", position.y);
            settings.setNumber("toolbarWindowWidth", root->size().width);
            settings.setNumber("toolbarWindowHeight", root->size().height);
        }
    }

    void restoreToolbar(bool animated = false) {
        restoringToolbar = true;
        if (settings.boolean("toolbarFloating")) {
            area->restoreFloating(settings.string("toolbarFloatingLayout"),
                {static_cast<float>(settings.number("toolbarX")), static_cast<float>(settings.number("toolbarY"))},
                {static_cast<float>(std::clamp(settings.number("toolbarWindowWidth", 640), 32.0, 65535.0)),
                 static_cast<float>(std::clamp(settings.number("toolbarWindowHeight", 100), 32.0, 65535.0))}, animated);
        }
        // Seed its previous content size before the first layout. Preferred toolbar
        // thickness otherwise starts at the compact default on every launch.
        if (auto* tabs = area->tabsOf("toolbar"); tabs && !tabs->area()->floating()) {
            auto* bar = tabs->panelContent(*tabs->indexOf("toolbar"));
            const float width = static_cast<float>(settings.number("toolbarWidth"));
            const float height = static_cast<float>(settings.number("toolbarHeight"));
            if (width > 0 && height > 0 && width <= 65535 && height <= 65535) {
                bar->measure({width, height});
                bar->arrange({0, 0, width, height});
            }
        }
        restoringToolbar = false;
    }

    void setTheme(std::string key, std::string value) {
        saveAppearance(key, value);
        applyTheme(app, appearance(), true);
        refreshAppearanceMenus();
    }

    void refreshAppearanceMenus() {
        rebuildMenus();
        if (options.embedded && options.embedded->appearanceChanged) options.embedded->appearanceChanged();
    }

    std::vector<std::string> recentFiles() const { return settings.strings("recentFiles"); }

    void addRecent(const std::string& path) {
        std::vector<std::string> recent = recentFiles();
        std::erase(recent, path);
        recent.insert(recent.begin(), path);
        if (recent.size() > recentLimit)
            recent.resize(recentLimit);
        settings.setStrings("recentFiles", recent);
        saveSettings();
        rebuildMenus();
        if (options.onProjectPath) options.onProjectPath(path);
    }

    // ---- the window ----

    void rememberWindowSize() {
        if (!window || window->fullScreen()) return;
        const auto state = window->windowState();
        if (state == glw::platform::WindowState::Minimized) return;
        maximized = state == glw::platform::WindowState::Maximized;
        const auto size = window->ui().size();
        if (!maximized && size.width > 0 && size.height > 0)
            normalSize = size;
    }

    void build() {
        auto dock = std::make_unique<StudioDockArea>();
        dock->onLayout = [this] {
            rememberWindowSize();
            if (page() && fullScreenAction)
                if (const auto* host = currentWindow()) fullScreenAction->setChecked(host->fullScreen());
        };
        area = dock.get();

        // the graphs in the middle: dock tabs of the area's center stack (closed, moved, floated as any panel), the stack kept
        // with its room when none is open
        documents = &area->setCenterStack();
        area->setCenterFixed(true);                 // the graphs stay there: not floated, no tool among them
        area->setOnTabMenu([](const std::string&, std::vector<glw::MenuItem>& items) { giveIcons(items); });     // a tab's menu
        glw::Widget* center = area->center();
        area->setOnPanelShown([this](glw::DockTabs&, const std::string& id) {
            if (id.rfind(graphPrefix, 0) != 0)
                return;
            currentGraphName = id.substr(std::string_view(graphPrefix).size());
            showGraphActions();
            if (myScript)
                myScript->setCurrentGraph(currentGraphName);
        });
        // a graph's tab closed: its view goes (the graph stays in the script: My Script opens it again)
        area->setOnPanelClosing([this](const std::string& id) {
            if (id == "toolbar") rememberToolbar();
        });
        area->setOnPanelClosed([this](glw::DockPanel panel) {
            if (auto it = panelActions.find(panel.id); it != panelActions.end())
                it->second->setChecked(false);
            if (panel.id == "profiler") {
                profiler = nullptr;
                run->enableProfiling(false);
                return;
            }
            if (panel.id.rfind(graphPrefix, 0) != 0) {
                hiddenPanels.emplace(panel.id, std::move(panel));
                return;
            }
            const std::string name = panel.id.substr(std::string_view(graphPrefix).size());
            views.erase(name);
            if (currentGraphName == name) {
                currentGraphName.clear();
                if (myScript)
                    myScript->setCurrentGraph({});
            }
        });

        auto scriptPanel = std::make_unique<MyScriptPanel>(doc);
        myScript = scriptPanel.get();
        myScript->setGraphOpenQuery([this](const std::string& graph) { return views.contains(graph); });
        myScript->setOnOpenGraph([this](const std::string& graph) { showGraph(graph, true); });
        myScript->setOnEventChosen([this](const std::string& graph, fg::NodeId node, bool show) {
            if (GraphView* g = showGraph(graph)) {
                g->select({node});
                if (show)
                    g->showNode(node);
            }
        });
        myScript->setOnMessage([this](glw::LocalizedText text) { status->showMessage(std::move(text), 4s); });
        area->addPanel({.id = "myScript", .title = tr("My Script"), .content = atLeast(std::move(scriptPanel), sidePanelLeast)}, center,
                       glw::DockSide::Start, 0.2f);
        // what is chosen in My Script, or selected in a graph: its properties
        auto detailsPanel = std::make_unique<DetailsPanel>(doc);
        details = detailsPanel.get();
        {
            const std::vector<std::string> closed = settings.strings("detailsClosed");
            details->setClosedSections({closed.begin(), closed.end()});
        }
        details->setOnSectionsChanged([this](const std::set<std::string>& closed) {
            settings.setStrings("detailsClosed", {closed.begin(), closed.end()});
            saveSettings();
        });
        details->setOnMessage([this](glw::LocalizedText text) { status->showMessage(std::move(text), 4s); });
        myScript->setOnSelectionChanged([this] {
            const std::optional<MyScriptPanel::Selection>& chosen = myScript->selection();
            if (!chosen) {
                if (details->mode() != DetailsPanel::Mode::Nodes)
                    details->showNothing();
                return;
            }
            switch (chosen->member) {
            case core::Member::Variable: details->showVariable({}, chosen->name); break;
            case core::Member::Local: details->showVariable(chosen->owner, chosen->name); break;
            case core::Member::Function:
            case core::Member::EventGraph: details->showGraph(chosen->name); break;
            case core::Member::Struct: details->showStruct(chosen->name); break;
            }
        });
        area->addPanel({.id = "details", .title = tr("Details"), .content = atLeast(std::move(detailsPanel), sidePanelLeast)}, center,
                       glw::DockSide::End, 0.24f);
        // what a run prints
        auto output = std::make_unique<glw::TextEdit>();
        log = output.get();
        log->setReadOnly(true);
        log->setUndoEnabled(false);
        constexpr core::OutputLogLimits limits;
        log->setMaximumLineCount(limits.lines);
        log->setMaximumTextBytes(limits.bytes);
        log->setLineNumbers(false);
        // its menu: Copy, Select All, and Clear
        log->setOnContextMenu([this](std::vector<glw::MenuItem>& items) {
            items.push_back(glw::MenuItem::separatorItem());
            items.push_back({.text = tr("Clear"), .onTriggered = [this] { log->setText(""); },
                             .enabled = log->lineCount() > 1 || !log->line(0).empty()});
            giveIcons(items);
        });
        area->addPanel({.id = "output", .title = tr("Output Log"), .content = atLeast(inset(std::move(output)), bottomPanelLeast)}, center,
                       glw::DockSide::Bottom, 0.24f);
        // what the compiler says, what was found: beside it
        auto results = std::make_unique<CompileResultsPanel>(doc);
        compileResults = results.get();
        compileResults->setOnActivated([this](const std::string& graph, fg::NodeId node) { focusNode(graph, node); });
        compileResults->setOnSummaryChanged([this](int errors, int warnings) { showCompileState(errors, warnings); });
        auto findPanel = std::make_unique<FindPanel>(doc);
        find = findPanel.get();
        find->setOnActivated([this](const std::string& graph, fg::NodeId node) { focusNode(graph, node); });
        find->setOnDeclaration([this](fg::ScriptRef::Declaration declaration, const std::string& graph, const std::string& name) {
            showDeclaration(declaration, graph, name);
        });
        myScript->setOnFindReferences([this](core::Member member, const std::string& owner, const std::string& name) {
            fg::RefTarget target;
            switch (member) {
            case core::Member::EventGraph: target = {fg::RefTarget::Kind::Definition, "event:" + name, {}}; break;
            case core::Member::Function: target = {fg::RefTarget::Kind::Function, name, {}}; break;
            case core::Member::Struct: target = {fg::RefTarget::Kind::Struct, name, {}}; break;
            case core::Member::Variable:
            case core::Member::Local: target = {fg::RefTarget::Kind::Variable, name, owner}; break;
            }
            showReferences(target);
        });
        myScript->setOnFindHostReferences([this](const std::string& id) { showReferences({fg::RefTarget::Kind::Definition, id, {}}); });
        // the debugger: the call stack, the variables and the watches of the run (the session made for it now)
        run = std::make_unique<core::RunSession>(doc, uiThread);
        auto debugPanel = std::make_unique<DebugPanel>(doc, *run);
        debugger = debugPanel.get();
        debugger->restoreSplit(settings);
        debugger->setWatchStore([this](const std::string& path) { return settings.strings("watches:" + path); },
                                [this](const std::string& path, const std::vector<std::string>& watches) {
                                    settings.setStrings("watches:" + path, watches);
                                    saveSettings();
                                });
        debugger->setOnLocation([this](const std::string& graph, fg::NodeId node) { focusNode(graph, node); });
        // what the compiler says, what was found: beside the Output Log; the debugger beside the Details. A layout saved
        // before them does not know them: they are put there after it is restored (it would put them in its first stack)
        std::vector<std::pair<glw::DockPanel, const char*>> added;
        added.emplace_back(glw::DockPanel{.id = "compileResults", .title = tr("Compile Results"), .content = atLeast(std::move(results), bottomPanelLeast)}, "output");
        added.emplace_back(glw::DockPanel{.id = "findResults", .title = tr("Find Results"), .content = atLeast(std::move(findPanel), bottomPanelLeast)}, "output");
        added.emplace_back(glw::DockPanel{.id = "debugger", .title = tr("Debugger"), .content = atLeast(inset(std::move(debugPanel)), debuggerLeast)}, "details");
        const auto width = settings.number("windowWidth", normalSize.width);
        const auto height = settings.number("windowHeight", normalSize.height);
        if (width >= 1 && width <= 65535 && height >= 1 && height <= 65535)
            normalSize = {static_cast<float>(width), static_cast<float>(height)};
        std::unique_ptr<glw::Widget> workspace = std::move(dock);
        if (options.wrapTutorialWorkspace) workspace = options.wrapTutorialWorkspace(std::move(workspace));
        if (auto* content = page()) {
            if (!dynamic_cast<glw::MajorTabPage*>(content))
                menuBar = &content->add(std::make_unique<glw::MenuBar>());
            workspace->setStretch(1);
            content->add(std::move(workspace));
            status = &content->add(std::make_unique<glw::StatusBar>());
        } else {
            window = &app.openWindow({.title = tr("FlowGraph Studio"), .size = normalSize}, std::move(workspace));
            status = &window->setStatusBar();
        }
        status->setText(tr("Ready"));
        compileState = &status->addPermanent(std::make_unique<glw::Label>(glw::Label::Props{.fontSize = 12}));
        showCompileState(compileResults->errors(), compileResults->warnings());
        runState = &status->addPermanent(std::make_unique<glw::Label>(glw::Label::Props{.text = tr("Idle"), .fontSize = 12, .muted = true}));

        makeRun();
        makeActions();
        makeToolBar();
        restorePanels(std::move(added));
        rebuildMenus();
        maximized = settings.boolean("windowMaximized");
        if (!page() && maximized && window->windowState() != glw::platform::WindowState::Maximized)
            window->toggleMaximizeWindow();
        if (!page() && settings.boolean("windowFullscreen")) {
            window->setFullScreen(true);
            fullScreenAction->setChecked(true);
        }

        // closing the window, quitting: what was not saved first
        auto persist = [this] { persistWorkspace(); };
        if (page()) {
            saveEmbeddedLayout = std::move(persist);
        } else if (options.embedded) {
            window->setOnCloseRequested([this, persist] {
                whenSaved([this, persist] {
                    run->detach();
                    persist();
                    window->close();
                    if (options.embedded->editorClosed) options.embedded->editorClosed();
                });
                return false;
            });
        } else {
            window->setOnCloseRequested([this] { return closeRequested([this] { window->close(); }); });
            app.setOnQuitRequested([this] { return closeRequested([this] { app.quit(); }); });
            app.setOnQuitting(std::move(persist));
        }

        doc.titleChanged.connect([this] { showTitle(); });
        doc.undoStateChanged.connect([this] { showUndoState(); });
        doc.changed.connect([this](bool structural) {
            if (structural)
                showScript();
            showGraphActions();                 // (what can be collapsed changes with the script)
        });
        doc.scriptReplaced.connect([this] { showScript(); });
        // another script: views of its own (not those of the graphs of the same name the other had)
        doc.scriptOpened.connect([this] {
            dropGraphs();
            showRunState(run->state());
            if (profiler) { run->enableProfiling(true); profiler->sync(); }
        });
    }

    void persistWorkspace() {
        rememberWindowSize();
        rememberToolbar();
        debugger->saveSplit(settings);
        settings.setNumber("windowWidth", normalSize.width);
        settings.setNumber("windowHeight", normalSize.height);
        settings.setBoolean("windowMaximized", maximized);
        if (window) settings.setBoolean("windowFullscreen", window->fullScreen());
        std::vector<std::string> hidden;
        for (const auto& [id, panel] : hiddenPanels) hidden.push_back(id);
        settings.setStrings("hiddenPanels", hidden);
        settings.setBoolean("profilerOpen", profiler != nullptr);
        saveLayout();
        if (settings.isDirty()) saveSettings();
    }

    void makeActions() {
        for (const auto& tool : tools) {
            const std::string id = tool.id;
            auto toggle = action(tr(tool.title), [this, id] {
                if (area->tabsOf(id)) area->closePanel(id);
                else if (id == "profiler") openProfiler();
                else showPanel(id);
            });
            toggle->setCheckable(true);
            toggle->setChecked(area->tabsOf(id) != nullptr);
            toggle->setIcon(studioIcon(tool.icon));
            panelActions.emplace(id, std::move(toggle));
        }
        using glw::platform::Key;
        newAction = action(tr("&New"), [this] { whenSaved([this] { newScript(); }); }, key(Key::N));
        openAction = action(tr("&Open..."), [this] { whenSaved([this] { chooseFile(); }); }, key(Key::O));
        saveAction = action(tr("&Save"), [this] { save({}); }, key(Key::S));
        saveAsAction = action(tr("Save &As..."), [this] { saveAs({}); }, key(Key::S, true));
        if (options.onProjectBrowserRequested) {
            browserAction = action(tr("Project Browser…"), [this] { requestProjectBrowser(); }, key(Key::O, true));
            browserAction->setIcon(studioIcon("project-browser"));
        }
        quitAction = action(page() ? tr("Close") : tr("&Quit"), [this] {
            if (page()) whenSaved(options.embedded->editorClosed);
            else window->requestClose();
        }, key(Key::Q));
        undoAction = action(tr("&Undo"), [this] { doc.undo(); }, key(Key::Z));
        redoAction = action(tr("&Redo"), [this] { doc.redo(); }, key(Key::Y));
        // on the graph shown
        const auto onGraph = [this](void (GraphView::*command)()) {
            return [this, command] {
                if (GraphView* g = currentGraph())
                    (g->*command)();
            };
        };
        cutAction = action(tr("Cu&t"), onGraph(&GraphView::cutSelection), key(Key::X));
        copyAction = action(tr("&Copy"), onGraph(&GraphView::copySelection), key(Key::C));
        pasteAction = action(tr("&Paste"), onGraph(&GraphView::paste), key(Key::V));
        duplicateAction = action(tr("D&uplicate"), onGraph(&GraphView::duplicateSelection), key(Key::D));
        selectAllAction = action(tr("Select &All"), onGraph(&GraphView::selectAll), key(Key::A));
        snapAction = action(tr("&Snap to Grid"), [this] {
            settings.setBoolean("snapToGrid", snapAction->checked());
            saveSettings();
            for (GraphView* g : graphViews())
                g->setSnapToGrid(snapAction->checked());
        });
        snapAction->setCheckable(true);
        findAction = action(tr("&Find in Script..."), [this] {
            showPanel("findResults");
            find->focusSearch();
        }, key(Key::F));
        findReferencesAction = action(tr("Find &References"), [this] { findReferencesOfSelection(); },
                                      {Key::F12, glw::platform::KeyModifiers::Shift});
        snapAction->setChecked(settings.boolean("snapToGrid", false));

        // running and debugging
        runAction = action(tr("&Run"), [this] {
            if (run->state() == core::RunState::Paused)
                run->resume();
            else if (!run->isActive() || hasPreview())
                startRun();
        }, {Key::F5});
        pauseAction = action(tr("&Pause"), [this] { run->pause(); }, {Key::F6});
        runPauseAction = action(tr("&Run"), [this] {
            if (!hasPreview() && (run->state() == core::RunState::Running || run->state() == core::RunState::Waiting))
                run->pause();
            else
                runAction->trigger();
        });          // (no shortcut of its own: F5 and F6 are the menu's)
        stopAction = action(tr("S&top"), [this] {
            if (hasPreview()) options.embedded->preview->close();
            else run->stop();
        }, {Key::F5, glw::platform::KeyModifiers::Shift});
        stepOverAction = action(tr("Step &Over"), [this] { run->stepOver(); }, {Key::F10});
        stepIntoAction = action(tr("Step &Into"), [this] { run->stepInto(); }, {Key::F11});
        stepOutAction = action(tr("Step O&ut"), [this] { run->stepOut(); }, {Key::F11, glw::platform::KeyModifiers::Shift});
        configureAction = action(tr("Launch &Configurations..."), [this] { editLaunches(); });
        collapseAction = action(tr("Collapse to &Function..."), onGraph(&GraphView::collapseSelection));
        frameSelectionAction = action(tr("&Frame Selection"), onGraph(&GraphView::frameSelection));
        frameAllAction = action(tr("&Frame All"), onGraph(&GraphView::frameAll));
        fullScreenAction = action(tr("F&ull Screen"), [this] {
            // Action::trigger already toggled the check. Wayland applies the window request asynchronously.
            if (fullScreenAction->checked()) rememberWindowSize();
            if (auto* w = currentWindow()) w->setFullScreen(fullScreenAction->checked());
        }, {Key::Enter, glw::platform::KeyModifiers::Shift | glw::platform::KeyModifiers::Alt});
        fullScreenAction->setCheckable(true);
        fullScreenAction->setChecked(currentWindow() && currentWindow()->fullScreen());
        collapseAction->setToolTip(tr("Moves the selected nodes into a new function and calls it in their place"));
        configureAction->setToolTip(tr("Edit the launch configurations of this script"));
        for (auto [a, icon] : {std::pair{newAction, "new"}, {openAction, "open"}, {saveAction, "save"}, {runAction, "continue"},
                               {pauseAction, "interrupt"}, {stopAction, "stop"}, {stepOverAction, "step-over"},
                               {stepIntoAction, "step-into"}, {stepOutAction, "step-out"}, {configureAction, "configure"},
                               {saveAsAction, "save-as"}, {quitAction, "exit"}, {undoAction, "undo"}, {redoAction, "redo"},
                               {cutAction, "cut"}, {copyAction, "copy"}, {pasteAction, "paste"}, {duplicateAction, "duplicate"},
                               {selectAllAction, "select-all"}, {findAction, "find"}, {findReferencesAction, "find-references"},
                               {collapseAction, "function"}, {fullScreenAction, "full-screen"}, {snapAction, "snap"},
                               {frameSelectionAction, "frame-selection"}, {frameAllAction, "frame-all"}})
            a->setIcon(studioIcon(icon));
        breakpointAction = action(tr("Toggle &Breakpoint"), [this] {
            if (GraphView* g = currentGraph())
                g->toggleBreakpoints();
        }, {Key::F9});
        breakpointAction->setIcon(studioIcon("breakpoint-add"));
        showRunState(core::RunState::Idle);
        showUndoState();
    }

    std::vector<glw::MenuItem> appearanceMenu() {
        const auto selection = appearance().string("colors", "system");
        std::vector<glw::MenuItem> colors{{.text = tr("As the System"),
                                           .onTriggered = [this] { setTheme("colors", "system"); },
                                           .checked = selection == "system"},
                                          glw::MenuItem::separatorItem()};
        for (const auto& [name, scheme] : schemes)
            colors.push_back({.text = schemeTitle(scheme),
                              .onTriggered = [this, n = std::string(name)] { setTheme("colors", n); },
                              .checked = selection == name});
        std::vector<glw::MenuItem> looks;
        for (const auto& [name, style] : styles)
            looks.push_back({.text = styleTitle(style),
                             .onTriggered = [this, n = std::string(name)] { setTheme("style", n); },
                             .checked = app.style() == style});
        return {{.text = tr("&Colors"), .items = std::move(colors), .icon = studioIcon("colors")},
                {.text = tr("&Style"), .items = std::move(looks), .icon = studioIcon("style")},
                {.text = tr("&Language"), .items = languageItems(), .icon = studioIcon("language")}};
    }

    void rebuildMenus() {
        if (!window && !page())
            return;
        std::vector<glw::MenuItem> recent;
        for (const std::string& path : recentFiles())
            recent.push_back({.text = glw::LocalizedText(path), .onTriggered = [this, path] { whenSaved([this, path] { open(path); }); }});
        if (!recent.empty()) {
            recent.push_back(glw::MenuItem::separatorItem());
            recent.push_back({.text = tr("Clear the List"), .onTriggered = [this] {
                                  settings.setStrings("recentFiles", {});
                                  saveSettings();
                                  rebuildMenus();
                              }});
        }

        std::vector<glw::MenuItem> panels;
        for (const auto& tool : tools)
            panels.push_back({.action = panelActions.at(tool.id)});
        std::vector<glw::MenuItem> file;
        if (!options.embedded) {
            file = {{.action = newAction}, {.action = openAction},
                    {.text = tr("Open &Recent"), .enabled = !recent.empty(), .items = std::move(recent)},
                    glw::MenuItem::separatorItem()};
        }
        file.push_back({.action = saveAction});
        if (!options.embedded) file.push_back({.action = saveAsAction});
        file.push_back(glw::MenuItem::separatorItem());
        if (options.onExtensionsRequested)
            file.push_back({.text = tr("Extensions…"), .onTriggered = [this] { options.onExtensionsRequested(*area); },
                            .icon = studioIcon("extensions")});
        if (browserAction) file.push_back({.action = browserAction});
        file.push_back({.action = quitAction});
        std::vector<glw::MenuItem> menus{
            {.text = tr("&File"), .items = std::move(file)},
            {.text = tr("&Edit"),
             .items = {{.action = undoAction},
                       {.action = redoAction},
                       glw::MenuItem::separatorItem(),
                       {.action = cutAction},
                       {.action = copyAction},
                       {.action = pasteAction},
                       {.action = duplicateAction},
                       {.text = tr("&Delete"), .onTriggered = [this] {
                            if (GraphView* g = currentGraph())
                                g->deleteSelection();
                        }, .shortcut = tr("Del")},
                       glw::MenuItem::separatorItem(),
                       {.action = selectAllAction},
                       glw::MenuItem::separatorItem(),
                       {.action = findAction},
                       {.action = findReferencesAction},
                       glw::MenuItem::separatorItem(),
                       {.action = collapseAction}}},
            {.text = tr("&View"),
             .items = {{.shortcut = tr("F"), .action = frameSelectionAction},          // (the graph's keys: no shortcut of
                       {.shortcut = tr("Home"), .action = frameAllAction},              // their own, a field typed in has them)
                       {.action = fullScreenAction},
                       glw::MenuItem::separatorItem(),
                       {.text = tr("Panels"), .items = std::move(panels)},
                       glw::MenuItem::separatorItem(),
                       {.action = snapAction},
                       {.text = tr("Grid Snap Si&ze"), .items = snapStepItems()},
                       glw::MenuItem::separatorItem()}},
            {.text = tr("&Debug"),
             .items = {{.action = runAction},
                       {.action = pauseAction},
                       {.action = stopAction},
                       glw::MenuItem::separatorItem(),
                       {.action = stepOverAction},
                       {.action = stepIntoAction},
                       {.action = stepOutAction},
                       glw::MenuItem::separatorItem(),
                       {.action = breakpointAction},
                       glw::MenuItem::separatorItem(),
                       {.text = tr("Execution &Speed"), .items = speedItems()},
                       {.enabled = options.launchConfigurations, .action = configureAction}}},
            {.text = tr("&Help"), .items = {{.text = tr("&About FlowGraph Studio"), .onTriggered = [this] { about(); }}}},
        };
        auto appearance = appearanceMenu();
        auto& view = menus[2].items;
        view.insert(view.end(), std::make_move_iterator(appearance.begin()), std::make_move_iterator(appearance.end()));
        if (options.onTutorialRequested) {
            auto& help = menus.back().items;
            help.insert(help.begin(), {.text = tr("Tutorials"), .onTriggered = options.onTutorialRequested});
        }
        if (options.onTutorialSamplesRequested) {
            auto& help = menus.back().items;
            help.insert(help.end() - 1, {.text = tr("Tutorial Samples"), .onTriggered = [this] {
                if (area) options.onTutorialSamplesRequested(*area);
            }});
        }
        giveIcons(menus);
        if (auto* document = dynamic_cast<glw::MajorTabPage*>(page())) {
            document->setMenus(std::move(menus));
            return;
        }
        if (!menuBar)
            menuBar = &window->setMenuBar(std::make_unique<glw::MenuBar>());
        giveIcons(menus);
        menuBar->setMenus(std::move(menus));
    }
    glw::MenuBar* menuBar = nullptr;

    // ---- what the document shows ----

    void showTitle() {
        if (page()) return;
        std::string name = doc.path().empty() ? (doc.title().empty() ? std::string() : doc.title()) : fileName(doc.path());
        glw::LocalizedText title = name.empty() ? tr("Untitled") : glw::LocalizedText(name);
        const std::string dirty = doc.isDirty() ? "*" : "";
        window->setTitle(tr("{name}{dirty} - {application}")
                             .arg("name", app.translator().resolve(title))
                             .arg("dirty", dirty)
                             .arg("application", options.applicationName));
    }

    // System, then every language there is a translation of, each in its own; chosen, it shows at once
    std::vector<glw::MenuItem> languageItems() {
        const std::string chosen = appearance().string("language", "system");
        std::vector<glw::MenuItem> items{{.text = tr("System"), .onTriggered = [this] { chooseLanguage("system"); }, .checked = chosen == "system"},
                                         glw::MenuItem::separatorItem()};
        for (const std::string& code : availableLanguages())
            items.push_back({.text = glw::LocalizedText(languageName(code)), .onTriggered = [this, code] { chooseLanguage(code); }, .checked = chosen == code});
        return items;
    }

    void chooseLanguage(const std::string& code) {
        if (appearance().string("language", "system") == code)
            return;
        saveAppearance("language", code);
        // at once: what GLWidgets shows of the texts follows by itself; what was made of them (the nodes' titles and pins,
        // the panels' rows, the window's title) is made again
        applyLanguage();
        for (GraphView* g : graphViews())
            g->refresh();
        details->rebuild();
        compileResults->refresh();
        find->refresh();
        debugger->refresh();
        showTitle();
        refreshAppearanceMenus();
    }

    // Full speed, or a delay between two nodes: slow motion, to watch the links (it applies at once, to a run too)
    std::vector<glw::MenuItem> speedItems() {
        std::vector<glw::MenuItem> items;
        for (auto [label, ms] : {std::pair{tr("Full Speed"), 0}, {tr("Slow (100 ms / node)"), 100}, {tr("Slower (300 ms / node)"), 300},
                                 {tr("Step by Step (1 s / node)"), 1000}})
            items.push_back({.text = label, .onTriggered = [this, ms] {
                                 speedMs = ms;
                                 run->setStepDelay(ms);
                                 rebuildMenus();
                             }, .checked = speedMs == ms});
        return items;
    }

    // The grid the nodes snap to: 10, 20 or 40 units (kept in the settings)
    std::vector<glw::MenuItem> snapStepItems() {
        std::vector<glw::MenuItem> items;
        const double now = settings.number("snapStep", 20);
        for (int step : {10, 20, 40})
            items.push_back({.text = tr("{step} units").arg("step", step), .onTriggered = [this, step] {
                                 settings.setNumber("snapStep", step);
                                 saveSettings();
                                 for (GraphView* g : graphViews())
                                     g->setSnapStep(float(step));
                                 rebuildMenus();
                             }, .checked = int(now) == step});
        return items;
    }

    // What the graph shown allows: its selection framed, collapsed into a function (two nodes or more that can be); after a
    // moment, once the selection settles (a rectangle dragged changes it at every move)
    void showGraphActions() {
        const auto update = [this] {
            GraphView* g = currentGraph();
            frameSelectionAction->setEnabled(g && !g->selectedNodes().empty());
            frameAllAction->setEnabled(g != nullptr);
            collapseAction->setEnabled(g && g->canCollapseSelection());
        };
        if (glw::Scheduler* s = app.context().scheduler)
            graphActionsTimer.start(*s, std::chrono::milliseconds(80), update);
        else
            update();
    }

    void showUndoState() {
        undoAction->setEnabled(doc.canUndo());
        redoAction->setEnabled(doc.canRedo());
        undoAction->setText(doc.canUndo() ? tr("&Undo {what}").arg("what", doc.undoLabel()) : tr("&Undo"));
        redoAction->setText(doc.canRedo() ? tr("&Redo {what}").arg("what", doc.redoLabel()) : tr("&Redo"));
    }

    // The graphs in tabs, what the script has in My Script: until the canvas and the panels are made, what there is.
    // A graph's view: told what to say in the status bar, snapping as the View menu says.
    std::unique_ptr<GraphView> makeGraphView(const std::string& name) {
        auto view = std::make_unique<GraphView>(doc, name);
        view->setSnapToGrid(snapAction && snapAction->checked());
        view->setSnapStep(float(settings.number("snapStep", 20)));
        view->setOnMessage([this](glw::LocalizedText text) { status->showMessage(std::move(text), 4s); });
        // while a run is paused: the values of pins, with their tooltips
        GraphView* g = view.get();
        view->setPinValues([this, g](fg::NodeId node, const std::string& pin, std::string& out) {
            return run && run->state() == core::RunState::Paused && run->pinText(g->graphName(), node, pin, out);
        });
        // nodes selected: their properties (what My Script had chosen let go)
        view->setOnSelectionChanged([this, g] {
            showGraphActions();
            if (!details)
                return;
            const std::set<fg::NodeId>& nodes = g->selectedNodes();
            if (!nodes.empty()) {
                if (myScript)
                    myScript->clearSelection();
                details->showNodes(g->graphName(), {nodes.begin(), nodes.end()});
            } else if (details->mode() == DetailsPanel::Mode::Nodes) {
                details->showNothing();
            }
        });
        view->setOnFindReferences([this, g](fg::NodeId id) {
            const fg::Graph* graph = doc.graph(g->graphName());
            if (const fg::Node* node = graph ? graph->findNode(id) : nullptr)
                showReferences(fg::referenceTargetOf(doc.script(), g->graphName(), *node));
        });
        // a call of a function clicked twice: the function's graph
        view->setOnNodeActivated([this, g](fg::NodeId id) {
            const NodeView* node = g->nodeView(id);
            if (!node)
                return;
            const fg::CompiledNode& cn = node->compiled();
            const auto function = cn.props.find("function");
            if (cn.defId == "func.call" && function != cn.props.end())
                showGraph(function->second, true);
        });
        return view;
    }

    // The tab of `graph` shown (opened, in the center stack, when it is not open); its view. None: no such graph.
    GraphView* showGraph(const std::string& graph, bool manualOpen = false) {
        const fg::Graph* g = doc.script().findGraph(graph);
        if (!g)
            return nullptr;
        const std::string id = graphPrefix + graph;
        const bool opening = !views.contains(graph);
        if (opening) {
            std::unique_ptr<GraphView> view = makeGraphView(graph);
            views[graph] = view.get();
            // a function's tab says so, as the Qt editor's
            area->addPanel({.id = id, .title = tabTitle(*g), .content = inset(std::move(view)), .animatePageChange = false},
                           documents, glw::DockSide::Center);
        }
        if (glw::DockTabs* tabs = area->tabsOf(id)) {
            tabs->setActive(*tabs->indexOf(id));
            if (opening && manualOpen && g->kind == fg::GraphKind::Function) {
                tabs->playPageDrop();
                views[graph]->playFunctionEntrance();
            }
        }
        currentGraphName = graph;
        if (myScript)
            myScript->setCurrentGraph(graph);
        return views[graph];
    }

    GraphView* graphView(const std::string& graph) const {
        const auto it = views.find(graph);
        return it == views.end() ? nullptr : it->second;
    }

    // ---- running ----

    void openProfiler() {
        if (options.embedded && options.embedded->debugTarget) run->setProfileTarget(options.embedded->debugTarget());
        if (!profiler) {
            run->enableProfiling(true);
            auto panel = std::make_unique<ProfilerPanel>(*run, [this](std::string graph, fg::NodeId node) { focusNode(graph, node); });
            profiler = panel.get();
            dockTool({.id = "profiler", .title = tr("Script Profiler"), .content = std::move(panel)});
        }
        showPanel("profiler");
        profiler->sync();
    }

    void makeRun() {
        if (!run)
            run = std::make_unique<core::RunSession>(doc, uiThread);
        run->stateChanged.connect([this](core::RunState state) {
            showRunState(state);
            if (profiler) profiler->sync();
            if (state == core::RunState::Idle) {
                launches.restore();         // the working directory and the variables of the run, put back
                if (closeWhenStopped)
                    uiThread.post(std::exchange(closeWhenStopped, {}));
            }
        });
        run->paused.connect([this](const std::string& graph, int node) {
            // the graph it stopped in shown, the node in view
            for (GraphView* g : graphViews())
                g->setDebugNode(0);
            if (GraphView* g = showGraph(graph)) {
                g->setDebugNode(fg::NodeId(node));
                g->showNode(fg::NodeId(node));
            }
            showPanel("debugger");
            status->showMessage(tr("Paused at '{graph}'").arg("graph", graph), 5s);
            if (hasPreview() && options.embedded->preview->revealDebugger)
                options.embedded->preview->revealDebugger();
        });
        run->resumed.connect([this] {
            for (GraphView* g : graphViews())
                g->setDebugNode(0);
        });
        run->finished.connect([this](bool ok, const std::string& message) {
            for (GraphView* g : graphViews())
                g->setDebugNode(0);
            // (its message is in the Output Log already: the run's "--- failed: ... ---")
            status->showMessage(ok ? tr("The run ended") : tr("The run failed: see the Output Log"), 4s);
        });
        // what the run says, in the colors of its level (the theme's); its own lines ("--- running Main ---") muted
        run->logBatch.connect([this](std::span<const core::RunSession::LogEntry> entries) {
            // Earlier entries in a very large batch cannot appear in the retained history.
            if (entries.size() > log->maximumLineCount()) entries = entries.last(log->maximumLineCount());
            std::vector<glw::TextEdit::AppendLine> lines;
            lines.reserve(entries.size());
            for (const auto& [level, text] : entries) {
                auto tone = glw::LineTone::Normal;
                if (level == fg::LogLevel::Warning) tone = glw::LineTone::Warning;
                else if (level == fg::LogLevel::Error) tone = glw::LineTone::Error;
                else if (text.starts_with("--- ")) tone = glw::LineTone::Muted;
                lines.push_back({text, tone});
            }
            log->appendLines(lines);
        });
        run->notice.connect([this](core::RunNotice notice) {
            switch (notice) {
            case core::RunNotice::CompileErrors: status->showMessage(tr("The script has errors: it cannot run"), 5s); break;
            case core::RunNotice::StoppedByEdit: status->showMessage(tr("The script was changed: the run was stopped"), 5s); break;
            }
        });
        run->linkFired.connect([this](const std::string& graph, int from, int out, int to) {
            if (GraphView* g = graphView(graph))
                g->fireLink(fg::NodeId(from), out, fg::NodeId(to));
        });
    }

    bool hasPreview() const { return options.embedded && options.embedded->preview.has_value(); }

    void startRun() {
        if (!doc.extensionError().empty()) {
            status->showMessage(glw::LocalizedText(doc.extensionError()), 6s);
            return;
        }
        if (hasPreview()) {
            options.embedded->preview->open();
            return;
        }
        if (options.embedded) {
            if (!options.embedded->debugTarget) return;
            if (doc.isDirty()) {
                status->showMessage(tr("Save the script before attaching."), 4s);
                return;
            }
            if (!run->attach(options.embedded->debugTarget()))
                status->showMessage(tr("No running script to attach to."), 4s);
            return;
        }
        if (options.runEntry.empty()) {
            status->showMessage(tr("Nothing to run: the application has no event to start"), 4s);
            return;
        }
        std::vector<fg::Value> args = options.runArguments ? options.runArguments() : std::vector<fg::Value>{};
        int delay = speedMs;
        if (options.launchConfigurations) {
            // the configuration chosen: Main's arguments, its slow motion (unless the menu's speed says otherwise), its
            // working directory and variables while it runs
            const fg::standard::LaunchConfig& config = launches.current();
            args = {fg::standard::argsValue(rt.registry(), config.args)};
            if (delay == 0)
                delay = config.stepDelayMs;
            std::string error;
            if (!launches.apply(config, &error)) {
                glw::showMessage(*area, tr("Cannot start the script"),
                                 tr("Cannot change to the working directory '{path}': {error}").arg("path", config.cwd).arg("error", error),
                                 {tr("Close")});
                return;
            }
        }
        run->setStepDelay(delay);
        log->setText("");
        if (!run->start(options.runEntry, args))
            launches.restore();
    }

    // ---- launch configurations ----

    void makeToolBar() {
        auto bar = std::make_unique<glw::ToolBar>();
        bar->setButtonSizes(34.0f, 22.0f);         // as the Qt editor's (its icons 22)
        if (!options.embedded) {
            bar->addAction(newAction);
            bar->addAction(openAction);
        }
        bar->addAction(saveAction);
        if (browserAction) bar->addAction(browserAction);
        bar->addSeparator();
        bar->addAction(undoAction);
        bar->addAction(redoAction);
        bar->addSeparator();
        if (options.launchConfigurations) {
            auto box = std::make_unique<glw::ComboBox>();
            box->setToolTip(glw::ToolTip{.title = tr("Run:"), .text = tr("The launch configuration Run starts")});
            box->setOnChanged([this](std::size_t i) {
                if (i < launches.file().configs.size())
                    launches.select(launches.file().configs[i].name);
            });
            launchBox = &bar->addWidget(std::move(box));
            bar->addAction(configureAction);
        }
        bar->addAction(runPauseAction);
        bar->addAction(stopAction);
        bar->addSeparator();
        bar->addAction(stepOverAction);
        bar->addAction(stepIntoAction);
        bar->addAction(stepOutAction);
        // the graph shown: framed, snapped to its grid, its selection collapsed into a function
        bar->addSeparator();
        bar->addAction(frameSelectionAction);
        bar->addAction(frameAllAction);
        bar->addAction(snapAction);
        bar->addSeparator();
        bar->addAction(collapseAction);
        area->addToolBar("toolbar", tr("Toolbar"), std::move(bar), nullptr, glw::DockSide::Top, 0.05f, true);
        showGraphActions();
        showLaunches();
    }

    // The configurations in the toolbar's box: each name, with Main's arguments.
    void showLaunches() {
        if (!launchBox)
            return;
        const fg::standard::LaunchFile& file = launches.file();
        std::vector<glw::LocalizedText> items;
        std::size_t current = 0;
        for (std::size_t i = 0; i < file.configs.size(); ++i) {
            std::string args;
            for (const std::string& a : file.configs[i].args)
                args += (args.empty() ? "" : " ") + a;
            items.emplace_back(file.configs[i].name + (args.empty() ? std::string() : "  (" + args + ")"));
            if (file.configs[i].name == file.selected)
                current = i;
        }
        launchBox->setItems(std::move(items));
        launchBox->setCurrent(current);
    }

    void editLaunches() {
        showLaunchConfigurations(*area, launches.file(), [this](fg::standard::LaunchFile file) {
            std::vector<std::string> problems;
            if (launches.setFile(std::move(file), &problems))
                doc.refresh();
            for (const std::string& p : problems)
                log->append(app.translator().resolve(tr("Warning: {text}").arg("text", p)), glw::LineTone::Warning);
            showLaunches();
            if (doc.path().empty())
                status->showMessage(tr("The launch configurations are saved with the script"), 4s);
        });
    }

    void showRunState(core::RunState state) {
        const bool active = state != core::RunState::Idle, paused = state == core::RunState::Paused;
        const bool stopping = state == core::RunState::Stopping;
        if (runAction) {
            const bool previews = hasPreview();
            const bool attaches = options.embedded && options.embedded->debugTarget && !previews;
            const auto idleAction = previews ? tr("Preview") : options.embedded ? tr("Attach") : tr("&Run");
            runAction->setText(paused ? tr("&Continue") : idleAction);
            if (options.embedded) {
                stopAction->setText(previews ? tr("Close Preview") : tr("Detach"));
                stopAction->setIcon(studioIcon(previews ? "stop" : "detach"));
                runAction->setIcon(studioIcon(!paused && attaches ? "attach" : "continue"));
            }
            const bool canStart = previews || !options.embedded || attaches;
            const bool ready = doc.extensionError().empty();
            runAction->setEnabled(ready && !stopping && (paused || previews || (!active && canStart)));
            pauseAction->setEnabled(active && !paused && !stopping);
            stopAction->setEnabled(active && !stopping);
            stepOverAction->setEnabled(paused);
            stepIntoAction->setEnabled(paused);
            stepOutAction->setEnabled(paused);
            // the toolbar's: Pause while it runs, Continue while it is paused, Run otherwise
            const bool pauses = !previews && active && !paused && !stopping;
            runPauseAction->setEnabled(ready && !stopping && (active || canStart));
            runPauseAction->setText(pauses ? tr("&Pause") : paused ? tr("&Continue") : idleAction);
            runPauseAction->setToolTip(pauses ? tr("Pause (F6)") : paused ? tr("Continue (F5)") :
                                      options.embedded ? idleAction : tr("Run (F5)"));
            runPauseAction->setIcon(studioIcon(pauses ? "interrupt" : !paused && attaches ? "attach" : "continue"));
        }
        switch (state) {
        case core::RunState::Idle: runState->setText(doc.extensionError().empty() ? tr("Idle") : tr("Missing extensions")); break;
        case core::RunState::Running: runState->setText(tr("Running")); break;
        case core::RunState::Waiting: runState->setText(tr("Waiting")); break;
        case core::RunState::Paused: runState->setText(tr("Paused")); break;
        case core::RunState::Stopping: runState->setText(tr("Stopping")); break;
        }
    }

    GraphView* currentGraph() const { return graphView(currentGraphName); }

    void restorePanels(std::vector<std::pair<glw::DockPanel, const char*>> added) {
        const std::string layout = settings.string("layout");
        const auto known = glw::DockArea::panelsIn(layout);
        const auto hidden = settings.strings("hiddenPanels");
        const auto isHidden = [&](std::string_view id) { return std::ranges::find(hidden, id) != hidden.end(); };

        // Old layouts may be missing tools introduced after they were saved. Put
        // those next to their default neighbours once the saved tree is in place.
        std::vector<std::pair<glw::DockPanel, const char*>> later;
        for (auto& [panel, beside] : added) {
            if (layout.empty() || isHidden(panel.id) || std::ranges::find(known, panel.id) != known.end())
                area->addPanel(std::move(panel), area->tabsOf(beside));
            else
                later.emplace_back(std::move(panel), beside);
        }
        if (settings.boolean("profilerOpen")) openProfiler();
        if (isHidden("toolbar") && !settings.boolean("toolbarFloating")) {
            const auto oldPlacement = settings.string("toolbarDockLayout");
            if (!oldPlacement.empty()) area->restoreLayout(oldPlacement);
        }
        settings.remove("toolbarDockLayout");
        settings.remove("toolbarTabBarHidden");
        // Close the default panels before restoring the tree. The saved layout
        // also carries their remembered positions, so it can replace those defaults.
        for (const auto& id : hidden)
            if (std::ranges::any_of(tools, [&](const auto& tool) { return id == tool.id; }))
                area->closePanel(id);
        if (!layout.empty()) area->restoreLayout(layout);
        for (auto& [panel, beside] : later) {
            if (auto* tabs = area->tabsOf(beside)) area->addPanel(std::move(panel), tabs);
            else dockTool(std::move(panel));
        }
        if (layout.empty()) {
            if (!isHidden("output")) showPanel("output");
            if (!isHidden("details")) showPanel("details");
        }
        if (!isHidden("toolbar")) restoreToolbar();
        restoringToolbar = false;
        for (auto& [id, action] : panelActions)
            action->setChecked(area->tabsOf(id) != nullptr);
    }

    void dockTool(glw::DockPanel panel) {
        if (area->hasRememberedPlacement(panel.id)) {
            area->reopenPanel(std::move(panel));
            return;
        }
        const auto tool = std::ranges::find(tools, panel.id, &ToolPanel::id);
        for (const auto& neighbor : tools) {
            if (neighbor.side == tool->side)
                if (auto* tabs = area->tabsOf(neighbor.id)) {
                    area->addPanel(std::move(panel), tabs);
                    return;
                }
        }
        area->addPanel(std::move(panel), area->center(), tool->side, tool->side == glw::DockSide::Start ? 0.2f : 0.24f);
    }

    // The tab of the panel `id` shown.
    void showPanel(const std::string& id) {
        if (auto hidden = hiddenPanels.extract(id); !hidden.empty()) {
            if (id == "toolbar") {
                area->reopenPanel(std::move(hidden.mapped()));
                restoreToolbar(true);
            } else {
                dockTool(std::move(hidden.mapped()));
            }
        }
        if (auto it = panelActions.find(id); it != panelActions.end())
            it->second->setChecked(true);
        if (glw::DockTabs* tabs = area->tabsOf(id))
            if (const std::optional<std::size_t> index = tabs->indexOf(id))
                tabs->setActive(*index);
    }

    // A node in view, selected, in its graph (a comment's graph: shown).
    void focusNode(const std::string& graph, fg::NodeId node) {
        GraphView* g = showGraph(graph);
        if (!g || node == 0)
            return;
        g->select({node});
        g->showNode(node);
    }

    // A declaration that uses a struct, found: in the Details panel (a local's, a parameter's function shown).
    void showDeclaration(fg::ScriptRef::Declaration declaration, const std::string& graph, const std::string& name) {
        using D = fg::ScriptRef::Declaration;
        switch (declaration) {
        case D::Variable: details->showVariable({}, name); break;
        case D::Local:
            showGraph(graph);
            details->showVariable(graph, name);
            break;
        case D::Input:
        case D::Output:
            showGraph(graph);
            details->showGraph(graph);
            break;
        case D::Field: details->showStruct(name.substr(0, name.find('.'))); break;
        case D::None: return;
        }
        showPanel("details");
    }

    void showReferences(const fg::RefTarget& target) {
        find->findReferences(target);
        showPanel("findResults");
        status->showMessage(tr("{count} reference(s) of {what}").arg("count", find->resultCount()).arg("what", target.describe()), 4s);
    }

    // Shift+F12: what My Script has selected, when it has the focus; otherwise the node selected in the graph shown.
    void findReferencesOfSelection() {
        if (const std::optional<MyScriptPanel::Selection>& chosen = myScript->selection(); chosen && myScript->hasFocusInside()) {
            switch (chosen->member) {
            case core::Member::Function: showReferences({fg::RefTarget::Kind::Function, chosen->name, {}}); return;
            case core::Member::Struct: showReferences({fg::RefTarget::Kind::Struct, chosen->name, {}}); return;
            case core::Member::Variable:
            case core::Member::Local: showReferences({fg::RefTarget::Kind::Variable, chosen->name, chosen->owner}); return;
            case core::Member::EventGraph: break;
            }
        }
        GraphView* g = currentGraph();
        const fg::Graph* graph = g ? doc.graph(g->graphName()) : nullptr;
        const fg::Node* node = graph && g->selectedNodes().size() == 1 ? graph->findNode(*g->selectedNodes().begin()) : nullptr;
        if (!node) {
            status->showMessage(tr("Select a node, or a variable, function or struct in My Script, to find its references"), 4s);
            return;
        }
        showReferences(fg::referenceTargetOf(doc.script(), g->graphName(), *node));
    }

    void showCompileState(int errors, int warnings) {
        if (!compileState)
            return;
        compileState->setText(errors || warnings ? tr("{errors} error(s), {warnings} warning(s)").arg("errors", errors).arg("warnings", warnings) : tr("OK"));
        compileState->setColor(errors ? glw::Color{0.92f, 0.36f, 0.36f, 1} : warnings ? glw::Color{0.95f, 0.70f, 0.30f, 1} : glw::Color{0.35f, 0.80f, 0.50f, 1});
    }

    std::vector<GraphView*> graphViews() const {
        std::vector<GraphView*> all;
        for (const auto& [name, view] : views)
            all.push_back(view);
        return all;
    }

    // Every graph's tab closed (another script).
    void dropGraphs() {
        for (const auto& [name, view] : std::map<std::string, GraphView*>(views))
            closeGraph(name);
        currentGraphName.clear();
    }

    // The graphs open follow the script: a graph gone, its tab closed; a script just opened, its event graphs open.
    // A graph's tab: its name (a function's says so, as the Qt editor's).
    static glw::LocalizedText tabTitle(const fg::Graph& g) {
        return glw::LocalizedText(g.kind == fg::GraphKind::Function ? "\u0192 " + g.name : g.name);
    }

    void showScript() {
        const fg::Script& script = doc.script();
        // a graph renamed (in My Script, the Details, by an undo): one open graph's name gone, one graph not known before of
        // the same kind - its tab stays, with the new name
        std::vector<std::string> gone;
        for (const auto& [name, view] : views)
            if (!script.findGraph(name))
                gone.push_back(name);
        std::vector<const fg::Graph*> added;
        for (const fg::Graph& g : script.graphs)
            if (!knownGraphs.contains(g.name))
                added.push_back(&g);
        if (gone.size() == 1 && added.size() == 1 && views[gone[0]]->kindOfGraph() == added[0]->kind) {
            renameGraphView(gone[0], *added[0]);
            gone.clear();
        }
        for (const std::string& name : gone)
            closeGraph(name);
        knownGraphs.clear();
        for (const fg::Graph& g : script.graphs)
            knownGraphs.insert(g.name);
        if (views.empty()) {
            for (const fg::Graph& g : script.graphs)
                if (g.kind == fg::GraphKind::Event)
                    showGraph(g.name);
        }
        if (!views.contains(currentGraphName))
            currentGraphName = views.empty() ? std::string() : views.begin()->first;
        myScript->setCurrentGraph(currentGraphName);
    }

    void renameGraphView(const std::string& from, const fg::Graph& to) {
        GraphView* view = views[from];
        views.erase(from);
        views[to.name] = view;
        area->renamePanel(graphPrefix + from, graphPrefix + to.name, tabTitle(to));
        view->setGraphName(to.name);
        if (currentGraphName == from) {
            currentGraphName = to.name;
            myScript->setCurrentGraph(to.name);
        }
    }

    // ---- files ----

    void newScript() {
        doc.newScript(options.newScript);
        launches.scriptCreated();
        showLaunches();
        status->showMessage(tr("A new script"), 3s);
    }

    bool open(const std::string& given, std::string* failure = nullptr, std::string extensionError = {}) {
        // by its whole path: what the document and the files opened lately keep (a command line's may be relative)
        std::error_code ec;
        const std::filesystem::path whole = std::filesystem::absolute(std::filesystem::path(std::u8string(given.begin(), given.end())), ec);
        const std::u8string text = (ec ? std::filesystem::path(std::u8string(given.begin(), given.end())) : whole.lexically_normal()).u8string();
        const std::string path(text.begin(), text.end());
        std::string error;
        if (!doc.load(path, &error, std::move(extensionError))) {
            if (failure) *failure = error;
            else if (!options.onOpenFailed || !options.onOpenFailed(path))
                glw::showMessage(*area, tr("The script was not opened"), glw::LocalizedText(error), {tr("Close")});
            return false;
        }
        // its launch configurations, and the plugins they name (the script compiled again when they bring nodes)
        std::vector<std::string> problems;
        if (launches.scriptOpened(path, &problems, doc.extensionError().empty()))
            doc.refresh();
        for (const std::string& p : problems)
            log->append(app.translator().resolve(tr("Warning: {text}").arg("text", p)), glw::LineTone::Warning);
        showLaunches();
        addRecent(path);
        if (doc.extensionError().empty()) status->showMessage(tr("Opened {file}").arg("file", path), 3s);
        else status->showMessage(tr("Missing extensions. Reopen the project after installation to run it."), 8s);
        return true;
    }

    std::vector<glw::platform::FileFilter> filters() const {
        return {{app.translator().resolve(tr("FlowGraph scripts")), "flow"}};
    }

    std::string folderOfScript() const {
        if (doc.path().empty())
            return {};
        const std::filesystem::path p(std::u8string(doc.path().begin(), doc.path().end()));
        const std::u8string folder = p.parent_path().u8string();
        return {folder.begin(), folder.end()};
    }

    void chooseFile() {
        app.showFileDialog({.kind = glw::platform::FileDialogKind::Open,
                            .title = app.translator().resolve(tr("Open a Script")),
                            .location = folderOfScript(),
                            .filters = filters()},
                           [this](glw::platform::FileDialogResult result) {
                               if (result.failed())
                                   glw::showMessage(*area, tr("No file dialog"), glw::LocalizedText(result.error), {tr("Close")});
                               else if (!result.files.empty())
                                   open(result.files.front());
                           },
                           currentWindow());
    }

    // Saved, then `then`: into its file, or one chosen (Save As) when it has none.
    void save(std::function<void()> then) {
        if (options.embedded) {
            const std::string error = options.embedded->applyScript(doc.script());
            if (!error.empty()) {
                glw::showMessage(*area, tr("The script was not saved"), glw::LocalizedText(error), {tr("Close")});
                return;
            }
            doc.markSaved();
            if (then) then();
            return;
        }
        if (doc.path().empty()) {
            saveAs(std::move(then));
            return;
        }
        saveTo(doc.path(), std::move(then));
    }

    void saveAs(std::function<void()> then) {
        std::string proposed = doc.path();
        if (proposed.empty())
            proposed = (doc.title().empty() ? doc.script().name : doc.title()) + ".flow";
        app.showFileDialog({.kind = glw::platform::FileDialogKind::Save,
                            .title = app.translator().resolve(tr("Save the Script")),
                            .location = proposed,
                            .filters = filters()},
                           [this, then = std::move(then)](glw::platform::FileDialogResult result) {
                               if (result.failed()) {
                                   glw::showMessage(*area, tr("No file dialog"), glw::LocalizedText(result.error), {tr("Close")});
                                   return;
                               }
                               if (result.files.empty())
                                   return;
                               std::string path = result.files.front();
                               if (std::filesystem::path(std::u8string(path.begin(), path.end())).extension().empty())
                                   path += ".flow";
                               saveTo(path, then);
                           },
                           currentWindow());
    }

    void saveTo(const std::string& path, const std::function<void()>& then) {
        std::string error;
        if (!doc.save(path, &error)) {
            glw::showMessage(*area, tr("The script was not saved"), glw::LocalizedText(error), {tr("Close")});
            return;
        }
        launches.scriptSaved(path);
        addRecent(path);
        status->showMessage(tr("Saved {file}").arg("file", path), 3s);
        if (then)
            then();
    }

    // `then` once what was not saved is saved, or the user said to leave it; nothing when the user cancels.
    void whenSaved(std::function<void()> then) {
        if (!doc.isDirty()) {
            then();
            return;
        }
        const std::string name = doc.path().empty() ? doc.title() : fileName(doc.path());
        glw::showMessage(*area, tr("Save the changes?"),
                         tr("The changes to {name} are lost if they are not saved.").arg("name", name),
                         {tr("Save"), tr("Don't Save"), tr("Cancel")},
                         [this, then = std::move(then)](std::optional<std::size_t> button) {
                             if (button == 0u)
                                 save(then);
                             else if (button == 1u)
                                 then();
                         });
    }

    // Whether the window may close now; when not, it closes (by `close`) once what was not saved is saved or left.
    bool closeRequested(std::function<void()> close) {
        if (run && run->isActive() && !run->isAttached()) {
            closeWhenStopped = [this, close = std::move(close)] {
                if (closeRequested(close))
                    close();
            };
            run->stop();
            status->showMessage(tr("Waiting for the script to stop before closing"), 4s);
            return false;
        }
        if (closing || !doc.isDirty())
            return true;
        whenSaved([this, close = std::move(close)] {
            closing = true;
            close();
        });
        return false;
    }

    void requestProjectBrowser() {
        if (page()) {
            options.onProjectBrowserRequested();
            return;
        }
        whenReadyToLeave(options.onProjectBrowserRequested);
    }

    void whenReadyToLeave(std::function<void()> then) {
        const auto leave = [this, then = std::move(then)] {
            persistWorkspace();
            closing = false;
            then();
        };
        if (closeRequested(leave)) leave();
    }

    void about() {
        glw::showMessage(*area, tr("About {application}").arg("application", options.applicationName),
                         tr("The editor and debugger of FlowGraph's standard applications, drawn by GLWidgets."),
                         {tr("Close")});
    }
};

Studio::Studio(glw::Application& app, fg::Runtime& rt, StudioOptions options) : impl_(std::make_unique<Impl>(app, rt, std::move(options))) {
    impl_->loadSettings();
    impl_->applyLanguage();
    impl_->build();
    impl_->newScript();
    impl_->showTitle();
}

Studio::~Studio() = default;

core::Document& Studio::document() {
    return impl_->doc;
}
core::RunSession& Studio::runSession() { return *impl_->run; }
std::optional<std::string> Studio::watchValue(const std::string& expression) const {
    return impl_->debugger->valueOf(expression, true);
}
std::string Studio::nodeCategory(const std::string& definition) const {
    const auto* def = impl_->doc.registry().findNode(definition);
    return def ? categoryShown(def->category) : std::string{};
}

glw::Window& Studio::window() {
    return *impl_->currentWindow();
}

glw::DockArea* Studio::tutorialArea() const { return impl_->area; }
glw::Widget* Studio::tutorialGraph() const { return impl_->currentGraph(); }
void Studio::revealTutorialPanel(std::string_view panel) { impl_->showPanel(std::string(panel)); }

void Studio::newScript() {
    impl_->newScript();
}

bool Studio::open(const std::string& path, std::string* error, std::string extensionError) {
    return impl_->open(path, error, std::move(extensionError));
}

void Studio::focusNode(const std::string& graph, fg::NodeId node) { impl_->focusNode(graph, node); }

void Studio::refreshProfileTarget() {
    if (impl_->options.embedded && impl_->options.embedded->debugTarget)
        impl_->run->setProfileTarget(impl_->options.embedded->debugTarget());
    if (impl_->profiler) impl_->profiler->sync();
}
std::vector<glw::MenuItem> Studio::appearanceMenu() { return impl_->appearanceMenu(); }
void Studio::openProfiler() { impl_->openProfiler(); }
void Studio::whenSaved(std::function<void()> then) { impl_->whenSaved(std::move(then)); }
void Studio::whenReadyToLeave(std::function<void()> then) { impl_->whenReadyToLeave(std::move(then)); }
bool Studio::isAttached() const { return impl_->run->isAttached(); }
bool Studio::attach(std::shared_ptr<fg::AsyncExecutor> target) { return impl_->run->attach(std::move(target)); }
void Studio::detach() { impl_->run->detach(); }

void Studio::runScript() {
    if (!impl_->run->isActive())
        impl_->startRun();
}

} // namespace fged::gl
