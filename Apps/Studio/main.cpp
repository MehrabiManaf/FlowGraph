// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: GPL-3.0-only
// flowstudio: FlowGraph Studio, the editor and debugger for command-line scripts and graphical forms.
//
//   flowstudio [script.flow | form.flowui] [options]
//
// Plugins are loaded like `flow` does: FLOW_PLUGIN_PATH and the plugins folder next to the program. The options are aids
// for tests and for the pictures of the documentation:
//   --profile             opens the script profiler (combine with --run to capture from entry)
//   --extensions          opens the offline extension manager
//   --run                 runs the script once it is open (what Debug > Run does)
//   --break GRAPH:NODE    a breakpoint on that node (its id) before the run; may be repeated
//   --screenshot FILE     saves a picture of the window as a PNG file after --delay, then exits (1: it could not)
//   --record FOLDER       saves --record-count pictures (frame_0000.png...) every --record-every ms from --delay on,
//                         then exits: the frames of a recording
//   --delay MS            when --screenshot or --record starts (1500 ms)
//   --frames N            draws N frames and exits: a smoke test (1: the frames did not reach the window)
//   --version             prints the version
//   --register-file-types / --unregister-file-types (Windows) manage per-user Open with entries
#include <FlowGraph/Runtime.hpp>
#include <FlowGraphExtensions/Project.hpp>
#include "ExtensionManager.hpp"
#include <FlowGraph/StandardApp.hpp>
#include <FlowGraph/Vm.hpp>
#include <FlowGraphGLEditor/Studio.hpp>
#include <GLWidgets/Widgets/Animation.hpp>
#include <GLWidgets/Widgets/Application.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/Docking.hpp>
#include "ProjectBrowser.hpp"
#include "TutorialSamples.hpp"
#include "Tutorials.hpp"

#ifdef FG_STUDIO_FLOWGUI
#include "Form.hpp"
#include "FormWorkspace.hpp"
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include "FileTypesWindows.hpp"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

#ifndef FG_VERSION
#define FG_VERSION "unknown"
#endif

namespace {

// The arguments, in UTF-8 (on Windows, from the wide command line: argv is in the code page, not every path fits it).
std::vector<std::string> arguments(int argc, char** argv) {
#ifdef _WIN32
    std::vector<std::string> result;
    int count = 0;
    if (LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &count)) {
        for (int i = 0; i < count; ++i) {
            const int size = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
            std::string arg(static_cast<std::size_t>(std::max(0, size - 1)), '\0');
            WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, arg.data(), size, nullptr, nullptr);
            result.push_back(std::move(arg));
        }
        LocalFree(wide);
        return result;
    }
#endif
    return {argv, argv + argc};
}

std::filesystem::path pathOf(const std::string& utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

// A program with a window and no console (Windows): what it prints goes to the console it was started from, if any.
// (Not when its output goes elsewhere already: into a file, a pipe.)
void attachConsole() {
#ifdef _WIN32
    const auto missing = [](DWORD which) {
        const HANDLE handle = GetStdHandle(which);
        return handle == nullptr || handle == INVALID_HANDLE_VALUE;
    };
    const bool out = missing(STD_OUTPUT_HANDLE), err = missing(STD_ERROR_HANDLE);
    if ((out || err) && AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* stream = nullptr;
        if (out)
            freopen_s(&stream, "CONOUT$", "w", stdout);
        if (err)
            freopen_s(&stream, "CONOUT$", "w", stderr);
    }
#endif
}

// Why it cannot start, where the user sees it: a message box on Windows (no console there), the error output elsewhere.
void fail(const std::string& message, bool quiet) {
    std::fprintf(stderr, "flowstudio: %s\n", message.c_str());
#ifdef _WIN32
    if (!quiet) {
        const std::string text = "FlowGraph Studio cannot start:\n\n" + message;
        std::wstring wide(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0)), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wide.data(), static_cast<int>(wide.size()));
        MessageBoxW(nullptr, wide.c_str(), L"FlowGraph Studio", MB_OK | MB_ICONERROR);
    }
#else
    (void)quiet;
#endif
}

// Dock shares are relative to their siblings. The editor populates the center
// with the current document, independently of the starting tool layout.
constexpr char scriptLayout[] = R"json({
    "split":"horizontal", "panes":[
        {"share":1142.82, "split":"vertical", "panes":[
            {"share":526.91, "split":"horizontal", "panes":[
                {"share":0.214419, "tabs":["myScript"], "hidden":true},
                {"share":0.785581, "split":"vertical", "panes":[
                    {"share":44.0023, "tabs":["toolbar"], "hidden":true},
                    {"share":478.908, "center":true}
                ]}
            ]},
            {"share":228.34, "split":"horizontal", "panes":[
                {"share":650.822, "tabs":["output"]},
                {"share":242, "tabs":["findResults"], "hidden":true},
                {"share":242, "tabs":["compileResults"], "hidden":true}
            ]}
        ]},
        {"share":381.178, "split":"vertical", "panes":[
            {"share":0.5, "tabs":["details"], "hidden":true},
            {"share":0.5, "tabs":["debugger"], "hidden":true}
        ]}
    ],
    "placements":{"profiler":{"stackmate":"output", "index":1, "side":2}}
})json";

class StudioProjects {
public:
    flowstudio::ExtensionManager extensions;
    StudioProjects(glw::Application& app, std::string plugins, bool offerTutorials)
        : app_(app), plugins_(std::move(plugins)), browser_(app, formsAvailable),
          tutorials_(app, [this](auto page, std::string_view panel, bool reveal) { return tutorialLocation(page, panel, reveal); },
              [this](bool form) -> std::vector<flowstudio::Tutorials::PracticeStep> {
#ifdef FG_STUDIO_FLOWGUI
                  if (form && form_) return flowstudio::makeIntroduction(app_, form_->logic(), &form_->form());
#endif
                  if (!form && script_) return flowstudio::makeIntroduction(app_, *script_, nullptr);
                  return {};
              }),
          offerTutorials_(offerTutorials) {}

    fged::gl::Studio& open(flowstudio::ProjectType type, const std::string& path, bool introduction = true,
                           const std::string& extensionError = {}) {
        const auto recent = [this](const std::string& file) { browser_.remember(file); };
        const auto browse = [this] { returnToBrowser(); };
        const auto samples = [this](glw::Widget& owner) { chooseSample(owner); };
        if (type == flowstudio::ProjectType::Form) {
#ifdef FG_STUDIO_FLOWGUI
            form_ = std::make_unique<flowgui::FormWorkspace>(app_, path, plugins_, flowgui::FormWorkspaceOptions{
                .onProjectPath = recent,
                .onProjectBrowserRequested = browse,
                .onExtensionsRequested = [this](glw::Widget& owner) { extensions.show(app_, owner, &form_->logic()); },
                .onOpenFailed = [this](const std::string& file, auto retry) {
                    return recover(flowstudio::ProjectType::Form, file, std::move(retry));
                },
                .onTutorialRequested = [this] { tutorials_.restart(true); },
                .onTutorialSamplesRequested = samples,
                .onDocumentReplacing = [this] { tutorials_.close(); },
                .wrapTutorialWorkspace = flowstudio::Tutorials::wrap,
                .initialExtensionError = extensionError
            });
            if (offerTutorials_ && introduction) tutorials_.offer(true);
            return form_->logic();
#else
            throw std::runtime_error("This build of FlowStudio does not include FlowGUI projects.");
#endif
        }

        auto runtime = std::make_unique<fg::Runtime>();
        fg::standard::registerStandardApp(runtime->registry());
        std::vector<std::string> errors;
        runtime->loadPluginsFromEnvironment("FLOW_PLUGIN_PATH", &errors);
        auto active = std::make_shared<fg::extensions::Packages>(fg::extensions::bundledPackages(plugins_));
        fg::extensions::loadApplicationPlugins(*runtime, plugins_, *active, errors);
        for (const auto& error : errors)
            std::fprintf(stderr, "flowstudio: plugin: %s\n", error.c_str());

        auto& registry = runtime->registry();
        auto editor = std::make_unique<fged::gl::Studio>(app_, *runtime, fged::gl::StudioOptions{
            .newScript = [&registry](fg::Script& script) { fg::standard::createMainTemplate(script, registry); },
            .runEntry = fg::standard::kMainEvent,
            .runArguments = [&registry] { return std::vector<fg::Value>{fg::standard::argsValue(registry, {})}; },
            .launchConfigurations = true,
            .onProjectPath = recent,
            .onProjectBrowserRequested = browse,
            .onExtensionsRequested = [this](glw::Widget& owner) { extensions.show(app_, owner, script_.get()); },
            .onOpenFailed = [this](const std::string& file) {
                return recover(flowstudio::ProjectType::Script, file, [this, editor = script_.get(), file](std::string reason) {
                    if (script_ && script_.get() == editor) script_->open(file, nullptr, std::move(reason));
                });
            },
            .onTutorialRequested = [this] { tutorials_.restart(false); },
            .onTutorialSamplesRequested = samples,
            .wrapTutorialWorkspace = flowstudio::Tutorials::wrap,
            .initialLayout = {scriptLayout, 888.6365f, 39.f, {"node/outputs"}}
        });
        editor->document().prepareExtensions = [active, host = runtime.get()](const fg::Script& script) {
            fg::extensions::activate(*host, script, *active);
        };
        editor->document().updateExtensions = [active, &registry, doc = &editor->document()](fg::Script& script) {
            fg::extensions::updateRequirements(script, registry, *active, {}, !doc->extensionError().empty());
        };
        std::string error;
        if (!path.empty() && !editor->open(path, &error, extensionError)) {
            editor->window().close();
            app_.setOnQuitRequested({});
            app_.setOnQuitting({});
            throw std::runtime_error(error);
        }
        scriptRuntime_ = std::move(runtime);
        script_ = std::move(editor);
        script_->document().scriptOpened.connect([this] { tutorials_.close(); });
        if (offerTutorials_ && introduction) tutorials_.offer(false);
        return *script_;
    }

    void showBrowser(const std::string& error = {}, const std::string& failedPath = {}) {
        browser_.show([this](flowstudio::ProjectType type, const std::string& path, bool introduction) {
                          try { open(type, path, introduction); }
                          catch (const std::exception&) {
                              if (recoverInBrowser(type, path, introduction)) return false;
                              throw;
                          }
                          return true;
                      },
                      [this](glw::Widget& owner) { chooseSample(owner); });
        if (!error.empty() && (failedPath.empty() || !recoverInBrowser(flowstudio::projectType(failedPath), failedPath, true)))
            browser_.warn(error);
    }

    glw::Window* window() const {
        if (script_) return &script_->window();
#ifdef FG_STUDIO_FLOWGUI
        if (form_) return &form_->window();
#endif
        return browser_.window();
    }

private:
    bool recoverInBrowser(flowstudio::ProjectType type, const std::string& path, bool introduction) {
        return recover(type, path, [this, type, path, introduction, source = browser_.window()](std::string reason) {
            if (!source || source != browser_.window()) return;
            if (reason.empty()) return browser_.retry(type, path, introduction);
            try {
                open(type, path, false, reason);
                browser_.close();
            } catch (const std::exception& e) { browser_.warn(e.what()); }
        });
    }

    bool recover(flowstudio::ProjectType type, const std::string& path, flowstudio::ExtensionManager::Reopen retry) {
        auto* host = window();
        if (!host || !host->ui().content() || path.empty()) return false;
        // Inspect only after a failed open. Ordinary loads, missing files and
        // parse errors never trigger a catalog request or replace the editor.
        try {
            if (type == flowstudio::ProjectType::Script)
                return extensions.restore(app_, *host->ui().content(), fg::Script::load(path), std::move(retry));
#ifdef FG_STUDIO_FLOWGUI
            auto project = flowgui::FormProject::load(path, flowgui::standardControls());
            return extensions.restore(app_, *host->ui().content(), project.logic, std::move(retry));
#endif
        } catch (const std::exception&) {
            // Keep the original open diagnostic when inspection also failed.
        }
        return false;
    }

    void chooseSample(glw::Widget& owner) {
        if (returning_) return;
        flowstudio::chooseTutorialSample(owner, formsAvailable, [this](const auto& sample, bool practice) {
            const auto leave = [this, sample = &sample, practice] {
                if (returning_) return;
                returning_ = true;
                app_.post([this, sample, practice] { openSample(*sample, practice); returning_ = false; });
            };
            if (script_) script_->whenReadyToLeave(leave);
#ifdef FG_STUDIO_FLOWGUI
            else if (form_) form_->whenReadyToLeave(leave);
#endif
            else leave();
        });
    }

    void openSample(const flowstudio::TutorialSample& sample, bool practice) {
        std::string copy;
        try {
            copy = flowstudio::createTutorialCopy(sample, practice,
                app_.platform().preferencesFolder("FlowGraph", "FlowGraph Studio"));
        } catch (const std::exception& error) {
            if (auto* current = window(); current && current->ui().content())
                glw::showMessage(*current->ui().content(), glw::tr("Could not open tutorial sample"),
                                 glw::LocalizedText(error.what()), {glw::tr("Close")});
            return;
        }
        closeProject();
        try {
            auto& editor = open(sample.type, copy, false);
            browser_.close();
            const flowgui::Form* form = nullptr;
#ifdef FG_STUDIO_FLOWGUI
            if (form_) form = &form_->form();
#endif
            if (practice) tutorials_.startSample(flowstudio::makePractice(sample, editor, form));
        } catch (const std::exception& error) {
            closeProject();
            browser_.close();
            showBrowser(error.what());
        }
    }

    flowstudio::Tutorials::Location tutorialLocation(flowstudio::Tutorials::Page page, std::string_view panel, bool reveal) {
        using Page = flowstudio::Tutorials::Page;
        glw::DockArea* area = nullptr;
        fged::gl::Studio* editor = nullptr;
        if (page == Page::Script && script_) {
            editor = script_.get();
            area = editor->tutorialArea();
        }
#ifdef FG_STUDIO_FLOWGUI
        else if (page != Page::Script && form_) {
            area = form_->tutorialArea(page == Page::Designer, reveal, panel);
            if (page == Page::FormLogic) editor = &form_->logic();
        }
#endif
        if (!area) return {};
        if (panel.empty()) return {area, nullptr};
        if (panel == "form-canvas") return {area, area->center()};
        if (panel == "graph" && editor) {
            auto* graph = editor->tutorialGraph();
            return {area, graph ? graph : area->center()};
        }
        // Opening the profiler starts collection. Explain the menu without
        // changing the user's profiling state.
        if (panel == "profiler" && !area->tabsOf(panel)) return {area, nullptr};
        if (reveal && editor) {
            if (panel == "myScript") editor->revealTutorialPanel("details");
            editor->revealTutorialPanel(panel);
        }
        auto* tabs = area->tabsOf(panel);
        if (!tabs || tabs->root() != area->root()) return {area, nullptr};
        const auto index = tabs->indexOf(panel);
        if (!index) return {area, nullptr};
        if (reveal && !editor) tabs->setActive(*index);
        return {area, tabs->panelContent(*index)};
    }

    void returnToBrowser() {
        if (returning_) return;
        returning_ = true;
        // Menu actions and save dialogs belong to the project being closed. Let their callbacks return first.
        app_.post([this] {
            showBrowser();
            closeProject();
            returning_ = false;
        });
    }

    void closeProject() {
        tutorials_.close();
        app_.setOnQuitRequested({});
        app_.setOnQuitting({});
        if (script_) script_->window().close();
        script_.reset();
        scriptRuntime_.reset();
#ifdef FG_STUDIO_FLOWGUI
        form_.reset();
#endif
    }

    glw::Application& app_;
    std::string plugins_;
#ifdef FG_STUDIO_FLOWGUI
    static constexpr bool formsAvailable = true;
    std::unique_ptr<flowgui::FormWorkspace> form_;
#else
    static constexpr bool formsAvailable = false;
#endif
    flowstudio::ProjectBrowser browser_;
    std::unique_ptr<fg::Runtime> scriptRuntime_;
    std::unique_ptr<fged::gl::Studio> script_;
    flowstudio::Tutorials tutorials_;
    bool offerTutorials_;
    bool returning_ = false;
};

// --screenshot, --record: pictures of the window, then the application ends.
class Pictures {
public:
    Pictures(glw::Application& app, const StudioProjects& projects) : app_(app), projects_(projects) {}

    void screenshot(std::string file, std::chrono::milliseconds delay) {
        start(delay, [this, file = std::move(file)] {
            saveImage(file, [this](const std::string& error) {
                if (!error.empty())
                    std::fprintf(stderr, "flowstudio: the screenshot was not saved: %s\n", error.c_str());
                app_.quit(error.empty() ? 0 : 1);
            });
        });
    }

    void record(std::filesystem::path folder, std::chrono::milliseconds delay, std::chrono::milliseconds every, int count) {
        std::error_code ignored;
        std::filesystem::create_directories(folder, ignored);
        folder_ = std::move(folder);
        every_ = every;
        count_ = count;
        start(delay, [this] { next(); });
    }

private:
    void saveImage(const std::string& file, std::function<void(const std::string&)> done) {
        if (auto* window = projects_.window()) window->saveImage(file, std::move(done));
        else done("No project window is open.");
    }

    void start(std::chrono::milliseconds delay, std::function<void()> fire) {
        if (glw::Scheduler* scheduler = app_.context().scheduler)
            timer_.start(*scheduler, delay, std::move(fire));
    }

    // a picture; once it is saved, the next one `every_` later
    void next() {
        char name[32];
        std::snprintf(name, sizeof name, "frame_%04d.png", taken_);
        const std::u8string path = (folder_ / name).u8string();
        saveImage(std::string(path.begin(), path.end()), [this](const std::string& error) {
            if (!error.empty()) {
                std::fprintf(stderr, "flowstudio: a picture was not saved: %s\n", error.c_str());
                app_.quit(1);
            } else if (++taken_ >= count_) {
                app_.quit(0);
            } else {
                start(every_, [this] { next(); });
            }
        });
    }

    glw::Application& app_;
    const StudioProjects& projects_;
    glw::Timer timer_;
    std::filesystem::path folder_;
    std::chrono::milliseconds every_{100};
    int count_ = 0;
    int taken_ = 0;
};

} // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> args = arguments(argc, argv);
#ifdef _WIN32
    if (args.size() == 2 && (args[1] == "--register-file-types" || args[1] == "--unregister-file-types")) {
        attachConsole();
        try {
            flowstudio::updateFileTypes(args[1] == "--register-file-types",
#ifdef FG_STUDIO_FLOWGUI
                                        true
#else
                                        false
#endif
            );
        } catch (const std::exception& error) {
            fail(error.what(), false);
            return 1;
        }
        return 0;
    }
#endif
    std::string script, screenshot, record;
    std::vector<std::pair<std::string, fg::NodeId>> breakpoints;
    int frames = -1, recordCount = 50;
    std::chrono::milliseconds delay{1500}, recordEvery{100};
    bool runAtStart = false, profile = false, extensions = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string& a = args[i];
        const bool more = i + 1 < args.size();
        if (a == "--") {
            if (more) script = args[i + 1];
            break;
        }
        if (a == "--version") {
            attachConsole();
            std::printf("flowstudio %s\n", FG_VERSION);
            return 0;
        } else if (a == "--extensions") {
            extensions = true;
        } else if (a == "--profile") {
            profile = true;
        } else if (a == "--run") {
            runAtStart = true;
        } else if (a == "--frames" && more) {
            frames = std::max(1, std::atoi(args[++i].c_str()));
        } else if (a == "--screenshot" && more) {
            screenshot = args[++i];
        } else if (a == "--record" && more) {
            record = args[++i];
        } else if (a == "--record-every" && more) {
            recordEvery = std::chrono::milliseconds(std::max(1, std::atoi(args[++i].c_str())));
        } else if (a == "--record-count" && more) {
            recordCount = std::max(1, std::atoi(args[++i].c_str()));
        } else if (a == "--delay" && more) {
            delay = std::chrono::milliseconds(std::max(0, std::atoi(args[++i].c_str())));
        } else if (a == "--break" && more) {
            const std::string& at = args[++i];
            const std::size_t colon = at.rfind(':');
            if (colon == std::string::npos || colon == 0) {
                attachConsole();
                std::fprintf(stderr, "flowstudio: --break %s: GRAPH:NODE expected\n", at.c_str());
                return 2;
            }
            breakpoints.emplace_back(at.substr(0, colon), static_cast<fg::NodeId>(std::atoi(at.c_str() + colon + 1)));
        } else if (a.starts_with("--")) {
            attachConsole();
            std::fprintf(stderr, "flowstudio: unknown option %s (see Apps/Studio/main.cpp)\n", a.c_str());
            return 2;
        } else {
            script = a;
        }
    }
    // a test or a picture: what fails is told on the error output, not in a message box
    const bool unattended = frames >= 0 || !screenshot.empty() || !record.empty();
    if (unattended)
        attachConsole();
    try {
#ifdef __linux__
        // Match the installed desktop entry in Wayland compositors and X11 launchers.
        setenv("SDL_APP_ID", "io.github.MehrabiManaf.FlowGraph", 0);
#endif
        glw::Application app;
        const bool executionRequested = runAtStart || profile || !breakpoints.empty();
        StudioProjects projects(app, fg::extensions::applicationPluginPath(), !unattended && !executionRequested && !extensions);
        fged::gl::Studio* opened = nullptr;
        if (!script.empty() || executionRequested) {
            try {
                auto& editor = projects.open(flowstudio::projectType(script), script);
                opened = &editor;
                for (const auto& [graph, node] : breakpoints)
                    editor.document().debugger().setBreakpoint(graph, node, true);
                if (profile) editor.openProfiler();
                if (runAtStart) editor.runScript();
            } catch (const std::exception& error) {
                if (unattended || executionRequested) throw;
                fged::gl::applyStudioPreferences(app, {});
                projects.showBrowser(error.what(), script);
            }
        } else {
            fged::gl::applyStudioPreferences(app, {});
            projects.showBrowser();
        }

        if (extensions && (opened || script.empty()) && projects.window() && projects.window()->ui().content())
            projects.extensions.show(app, *projects.window()->ui().content(), opened);
        Pictures pictures(app, projects);
        if (!screenshot.empty())
            pictures.screenshot(screenshot, delay);
        else if (!record.empty())
            pictures.record(pathOf(record), delay, recordEvery, recordCount);
        return app.run(frames);
    } catch (const std::exception& e) {
        fail(e.what(), unattended);
        return 1;
    }
}
