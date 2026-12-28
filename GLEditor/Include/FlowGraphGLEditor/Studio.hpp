// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// FlowGraph Studio on GLWidgets: the window of a script, its menus, its graphs in the middle and its panels docked around
// them, the status bar; opening and saving the script, the user's preferences (the theme, the files opened lately, where
// the panels are). One script at a time, as the Qt editor.
//
//   glw::Application app;
//   fged::gl::Studio studio(app, runtime, {.newScript = [&](fg::Script& s) { fg::standard::createMainTemplate(s, reg); }});
//   studio.open(path);
//   return app.run();
#include <FlowGraphEditorCore/Document.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace fg { class AsyncExecutor; }
namespace fg { class Translations; }
namespace fged::core { class RunSession; }
namespace glw {
class Application;
class DockArea;
class Window;
class Widget;
struct MenuItem;
}

namespace fged::gl {

struct EmbeddedPreview {
    std::function<void()> open;
    std::function<void()> close;
    std::function<void()> revealDebugger;
};

// For a host-owned document, Save applies the edit to the host (empty result on success).
// The debugger attaches to the executor currently processing that document.
struct EmbeddedHost {
    std::function<std::string(const fg::Script&)> applyScript;
    std::function<std::shared_ptr<fg::AsyncExecutor>()> debugTarget;
    std::function<void()> editorClosed;
    std::function<void(const std::string& language, fg::Translations& nodes)> loadNodeTexts;
    // An attached, empty vertical container owned by the host. It must outlive the Studio.
    glw::Widget* page = nullptr;
    // A host-owned run. The host attaches the debugger when it opens its preview.
    std::optional<EmbeddedPreview> preview;
    std::function<void()> appearanceChanged;
};

struct StudioOptions {
    std::string applicationName = "FlowGraph Studio";       // in the window's title, the dialogs
    // Where its preferences are kept: the system's folder for them (Platform::preferencesFolder), of this application.
    std::string organization = "FlowGraph";
    std::string settingsName = "FlowGraph Studio";
    // What a new script starts as (a template of the application); none: an empty event graph.
    std::function<void(fg::Script&)> newScript;
    // What Run starts: an event of the application (the standard applications' Main), with these arguments.
    std::string runEntry;
    std::function<std::vector<fg::Value>()> runArguments;
    // The standard applications' launch configurations (fg::standard::LaunchFile, next to the script): Run starts runEntry
    // with the arguments, working directory, environment and plugins of the configuration chosen in the toolbar.
    bool launchConfigurations = false;
    std::optional<EmbeddedHost> embedded;
    std::function<void(const std::string&)> onProjectPath;  // a successfully opened or saved script
    // Add a File menu command to return to the host's project browser. A page host handles its own save and close.
    std::function<void()> onProjectBrowserRequested;
    std::function<void(glw::Widget&)> onExtensionsRequested;
    // Return true if the host is handling an interactive file-open failure.
    std::function<bool(const std::string&)> onOpenFailed;
    std::function<void()> onTutorialRequested;
    std::function<void(glw::Widget&)> onTutorialSamplesRequested;
    std::function<std::unique_ptr<glw::Widget>(std::unique_ptr<glw::Widget>)> wrapTutorialWorkspace;
    // Use FlowGraph Studio's appearance preferences while keeping this editor's own layout settings.
    bool sharedAppearance = false;
    // Optional host-specific starting arrangement. A saved workspace always takes precedence.
    struct InitialLayout {
        std::string dockTree;
        float toolbarWidth = 0, toolbarHeight = 0;
        std::vector<std::string> closedSections;
    };
    InitialLayout initialLayout;
};

// Apply the same saved appearance and language to a host before opening its own windows.
void applyStudioPreferences(glw::Application& app, const StudioOptions& options);

class Studio {
public:
    // Opens its window, with a new script.
    Studio(glw::Application& app, fg::Runtime& rt, StudioOptions options = {});
    ~Studio();
    Studio(const Studio&) = delete;
    Studio& operator=(const Studio&) = delete;

    core::Document& document();
    core::RunSession& runSession();
    std::optional<std::string> watchValue(const std::string& expression) const;
    std::string nodeCategory(const std::string& definition) const;
    // Its window (open as long as it is).
    glw::Window& window();
    glw::DockArea* tutorialArea() const;
    glw::Widget* tutorialGraph() const;
    void revealTutorialPanel(std::string_view panel);
    // A new script, at once (what was not saved is lost: the menu asks first).
    void newScript();
    // The script of `path` (UTF-8), at once; false, and a message in the window, when it cannot be read.
    bool open(const std::string& path, std::string* error = nullptr, std::string extensionError = {});
    // Opens a graph and reveals a node in it, for navigation from an embedding host.
    void focusNode(const std::string& graph, fg::NodeId node);
    // What the Debug menu's Run does: the application's event started (the run's state in the status bar, what it prints in
    // the Output Log).
    void runScript();
    void openProfiler();
    void refreshProfileTarget();
    std::vector<glw::MenuItem> appearanceMenu();
    void whenSaved(std::function<void()> then);
    void whenReadyToLeave(std::function<void()> then);
    bool isAttached() const;
    bool attach(std::shared_ptr<fg::AsyncExecutor> target);
    void detach();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fged::gl
