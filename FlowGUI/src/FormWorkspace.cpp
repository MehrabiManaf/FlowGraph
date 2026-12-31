// SPDX-License-Identifier: GPL-3.0-only
#include "Designer.hpp"
#include "FormWorkspace.hpp"
#include "FormWindows.hpp"
#include "FileIo.hpp"
#include <FlowGraphGLEditor/Icons.hpp>
#include <FlowGraphEditorCore/RunSession.hpp>
#include <FlowGraphGLEditor/Studio.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Application.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/Docking.hpp>
#include <GLWidgets/Widgets/DockingHost.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/MajorTabs.hpp>
#include <GLWidgets/Widgets/Settings.hpp>
#include <GLWidgets/Widgets/ToolBar.hpp>
#include <GLWidgets/Widgets/WindowFrame.hpp>
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <map>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace flowgui {
namespace {
using glw::tr;
using Continuation = std::function<void()>;

std::string_view controlBindingId(std::string_view definition) {
    constexpr std::string_view hostVariablePrefix = fg::Registry::hostVariablePrefix;
    if (definition.starts_with(hostVariablePrefix)) return definition.substr(hostVariablePrefix.size());
    if (definition.starts_with("event:")) {
        definition.remove_prefix(6);
        if (definition.starts_with("Action.") && definition.ends_with(".Triggered"))
            return definition.substr(0, definition.size() - std::string_view(".Triggered").size());
        if (definition.starts_with("Timer.") && definition.ends_with(".Timeout"))
            return definition.substr(0, definition.size() - std::string_view(".Timeout").size());
    }
    else if (definition.starts_with("fn:")) definition.remove_prefix(3);
    else return {};
    const auto dot = definition.find('.');
    return dot == std::string_view::npos ? std::string_view{} : definition.substr(0, dot);
}

void stack(glw::Widget& widget, glw::Orientation direction = glw::Orientation::Vertical) {
    widget.setLayout(std::make_unique<glw::StackLayout>(direction, 6.0f));
}

constexpr char designerLayout[] = R"json({
    "split":"horizontal", "panes":[
        {"share":258.4, "split":"vertical", "panes":[
            {"share":0.23, "tabs":["form-project"], "hidden":true},
            {"share":0.42, "tabs":["form-palette"], "hidden":true},
            {"share":0.35, "tabs":["form-inspector"], "hidden":true}
        ]},
        {"share":881.888, "split":"vertical", "panes":[
            {"share":0.094359, "tabs":["form-toolbar"], "hidden":true},
            {"share":0.905641, "center":true}
        ]},
        {"share":379.712, "tabs":["form-details"], "hidden":true}
    ]
})json";

constexpr char logicLayout[] = R"json({
    "split":"horizontal", "panes":[
        {"share":0.608, "split":"vertical", "panes":[
            {"share":485.487, "split":"horizontal", "panes":[
                {"share":222, "tabs":["myScript"], "hidden":true},
                {"share":932.24, "split":"vertical", "panes":[
                    {"share":0.135706, "tabs":["toolbar"], "hidden":true},
                    {"share":0.864294, "center":true}
                ]}
            ]},
            {"share":187.563, "split":"horizontal", "panes":[
                {"share":666.24, "tabs":["output"]},
                {"share":242, "tabs":["compileResults"], "hidden":true},
                {"share":242, "tabs":["findResults"], "hidden":true}
            ]}
        ]},
        {"share":0.192, "split":"vertical", "panes":[
            {"share":0.473006, "tabs":["details"], "hidden":true},
            {"share":0.526994, "tabs":["debugger"], "hidden":true}
        ]}
    ],
    "placements":{"profiler":{"stackmate":"output", "index":1, "side":2}}
})json";

fged::gl::StudioOptions editorOptions() {
    fged::gl::StudioOptions options;
    options.applicationName = "FlowGUI";
    options.organization = "FlowGUI";
    options.settingsName = "Graph Editor";
    options.sharedAppearance = true;
    options.initialLayout = {logicLayout, 926.24f, 39.8f, {"node/inputs", "node/outputs"}};
    return options;
}

struct DesignerTool {
    const char* id;
    const char* title;
    const char* icon;
};
constexpr DesignerTool designerTools[] = {
    {"form-toolbar", "Toolbar", "toolbar"},
    {"form-project", "Project", "project-browser"},
    {"form-palette", "Palette", "style"},
    {"form-inspector", "Inspector", "struct"},
    {"form-details", "Details", "configure"},
};

class DocumentPage final : public glw::MajorTabPage {
public:
    DocumentPage(DocumentPage*& slot, std::function<void()> attached)
        : slot_(slot), attached_(std::move(attached)) { slot_ = this; }
    ~DocumentPage() override { slot_ = nullptr; }

    glw::MajorTabs* tabs() const { return dynamic_cast<glw::MajorTabs*>(parent()); }
    glw::Window* window() const { return root() ? dynamic_cast<glw::Window*>(root()->host()) : nullptr; }
    void setOnLayout(Continuation layout) { layout_ = std::move(layout); }
    size_t index() const {
        const auto* group = tabs();
        for (size_t i = 0; i < group->count(); ++i)
            if (group->content(i) == this) return i;
        return group->count();
    }
private:
    void arrangeContent(const glw::Rect& content) override {
        MajorTabPage::arrangeContent(content);
        if (layout_) layout_();
    }
    void onRootChanged() override { if (window()) attached_(); }
    DocumentPage*& slot_;
    std::function<void()> attached_;
    Continuation layout_;
};

class DocumentSession {
public:
    DocumentSession(FormProject project, std::string path, glw::Application& app, std::string plugins, glw::Settings& settings)
        : app_(app), settings_(settings), project_(std::move(project)), active_(project_.startup),
          form_(project_.forms.at(active_)), path_(std::move(path)), plugins_(std::move(plugins)) {}

    ~DocumentSession() {
        closePreview();
        alive_.reset();
        editor_.reset();
        for (auto* page : {logic_, designer_}) {
            if (!page || !page->tabs()) continue;
            auto* group = page->tabs();
            auto* window = page->window();
            group->removeTab(page->index());
            if (window && !group->count()) window->close();
        }
    }

    void attach(glw::MajorTabs& tabs, Continuation attached, Continuation saveRequested, Continuation browseRequested,
                std::vector<glw::MenuItem> fileMenu, std::unique_ptr<glw::ToolBar> toolbar, const FormWorkspaceOptions& host,
                const std::string& extensionError) {
        packages_ = extensionError.empty() ? fg::extensions::applicationPackages(plugins_, project_.logic)
                                           : fg::extensions::bundledPackages(plugins_);
        for (const auto& error : configureRuntime(runtime_, path_, plugins_, packages_)) std::cerr << error << '\n';
        const auto& catalog = standardControls();
        pluginForms_ = PluginForms(runtime_, packages_);
        for (const auto& [id, form] : project_.forms) registerProjectForm(runtime_.registry(), id, form, project_.forms.size() > 1);
        for (const auto& action : project_.actions) bindAction(runtime_.registry(), action);
        labelEvents();

        auto workspace = makeDesigner(app_, form_, catalog, {
            .persist = [this](const Form& form, const std::string& key) {
                rememberForm(key);
                bool renamed = updateBindings(form_.timers, form.timers, bindTimer);
                form.forEachItem([&](const FormItem& item) {
                    const auto& label = item.displayTitle().empty() ? item.id : item.displayTitle();
                    renamed |= runtime_.registry().renameHostVariable(formKey(active_, item.id), title(form_, label));
                });
                const bool actionsChanged = refreshActionEvents(active_, form);
                // Adding and removing items has its own binding callbacks. Ordinary property
                // edits should not rebuild the event catalogue for every form in the project.
                if (renamed || actionsChanged || key.starts_with("events:")) {
                    labelEvents(&form);
                    editor_->document().refresh();
                }
            },
            .itemAdded = [this](const FormItem& item) {
                auto named = item;
                named.id = formKey(active_, item.id);
                named.name = title(form_, item.displayTitle().empty() ? item.id : item.displayTitle());
                bindItem(runtime_.registry(), named);
                labelEvents();
                editor_->document().refresh();
            },
            .isIdReserved = [this](const std::string& id) { return reservedIds_.contains(formKey(active_, id)); },
            .editEvent = [this](const std::string& id, const std::string& event) { showEvent(id, event); },
            .hasBindings = [this](const RemovedItem& removed) {
                const auto definitions = bindingDefinitions(active_, removed);
                return std::ranges::any_of(editor_->document().script().graphs, [&](const fg::Graph& graph) {
                    return std::ranges::any_of(graph.nodes, [&](const fg::Node& node) { return definitions.contains(node.def); });
                });
            },
            .remove = [this](Form changed, const RemovedItem& removed) { remove(std::move(changed), removed); },
            .pluginForms = &pluginForms_,
            .embeddedEvents = &embeddedEvents_,
            .project = &project_,
            .activeForm = [this] { return active_; },
            .activateForm = [this](const std::string& id) { activateForm(id); },
            .editProject = [this](ProjectEdit edit) {
                auto next = snapshot();
                auto id = active_;
                const auto requirements = next.logic.extensions;
                edit(next, id);
                next.validate();
                if (!next.forms.contains(id)) throw std::runtime_error("Missing active form.");
                const bool requirementsChanged = requirements != next.logic.extensions;
                if (requirementsChanged) {
                    fg::extensions::activate(runtime_, next.logic, packages_, true);
                    pluginForms_ = PluginForms(runtime_, packages_);
                }
                closePreview();
                auto& doc = editor_->document();
                const bool imported = requirementsChanged || next.logic.graphs.size() != doc.script().graphs.size() ||
                                      next.logic.variables.size() != doc.script().variables.size() ||
                                      next.logic.structs.size() != doc.script().structs.size();
                swapDesign(next, id);
                project_.logic = std::move(next.logic);
                auto restore = [this, design = std::move(next), active = std::move(id)]() mutable {
                    closePreview();
                    swapDesign(design, active);
                    refreshDesigner_();
                };
                doc.recordHostEdit(imported ? "Import Form" : "Edit Project", std::move(restore), {}, imported ? &project_.logic : nullptr);
                if (!imported) doc.refresh();
            },
            .editAction = [this](const std::string& id, const char* field, fg::Json value) {
                auto found = std::ranges::find(project_.actions, id, &FormAction::id);
                if (found == project_.actions.end()) return;
                closePreview();
                editor_->document().recordHostEdit("Edit Action", [this, id, previous = found->settings]() mutable {
                    closePreview();
                    auto& action = *std::ranges::find(project_.actions, id, &FormAction::id);
                    std::swap(action.settings, previous);
                    runtime_.registry().renameHostVariable(action.key(), action.displayName());
                    restored();
                }, value.isString() ? "action:" + id + ":" + field : std::string{});
                found->settings.set(field, std::move(value));
                if (runtime_.registry().renameHostVariable(found->key(), found->displayName())) {
                    labelEvents();
                    editor_->document().refresh();
                }
            },
            .exportForm = [this](const std::string& id, const std::string& file) {
                if (!path_.empty() && std::filesystem::weakly_canonical(fg::file::path(file)) ==
                    std::filesystem::weakly_canonical(fg::file::path(path_)))
                    throw std::runtime_error("Export the form to a different file.");
                snapshot().subset(id).save(file);
            }
        });
        refreshDesigner_ = std::move(workspace.restored);
        auto designer = std::make_unique<DocumentPage>(designer_, attached);
        auto previewAction = std::make_shared<glw::Action>(tr("Preview"), [this] { openPreview(*designer_); });
        auto currentForm = std::make_shared<glw::Action>(tr("Preview Current Form"), [this] { openPreview(*designer_, true); });
        previewAction->setEnabled(extensionError.empty());
        currentForm->setEnabled(extensionError.empty());
        currentForm->setIcon(fged::gl::studioIcon("continue"));
        previewAction->setShortcut({glw::platform::Key::F5});
        previewAction->setIcon(fged::gl::studioIcon("continue"));
        workspace.importForm->setIcon(fged::gl::studioIcon("open"));
        fileMenu.insert(fileMenu.begin() + 2, glw::MenuItem{.action = std::move(workspace.importForm)});
        workspace.rootLayout->setIcon(fged::gl::studioIcon("frame-all"));
        workspace.deleteItem->setIcon(fged::gl::studioIcon("delete"));
        const auto historyAction = [this](bool undo) {
            auto action = std::make_shared<glw::Action>(undo ? tr("&Undo") : tr("&Redo"), [this, undo] {
                app_.post([this, undo, keep = std::weak_ptr<int>(alive_)] {
                    if (keep.expired()) return;
                    if (undo) editor_->document().undo();
                    else editor_->document().redo();
                });
            });
            action->setIcon(fged::gl::studioIcon(undo ? "undo" : "redo"));
            action->setShortcut({undo ? glw::platform::Key::Z : glw::platform::Key::Y, glw::platform::shortcutModifier});
            action->setEnabled(false);
            return action;
        };
        auto undo = historyAction(true), redo = historyAction(false);
        toolbar->addSeparator();
        toolbar->addAction(undo);
        toolbar->addAction(redo);
        toolbar->addSeparator();
        toolbar->addAction(previewAction);
        toolbar->addSeparator();
        toolbar->addAction(workspace.rootLayout);
        toolbar->addAction(workspace.deleteItem);
        workspace.view->addToolBar("form-toolbar", tr("Toolbar"), std::move(toolbar), nullptr, glw::DockSide::Top, 0.05f, true);
        designerArea_ = workspace.view.get();
        makeDesignerPanelActions();
        std::unique_ptr<glw::Widget> content = std::move(workspace.view);
        if (host.wrapTutorialWorkspace) content = host.wrapTutorialWorkspace(std::move(content));
        designer->add(std::move(content));
        fullScreenAction_ = std::make_shared<glw::Action>(tr("F&ull Screen"), [this] {
            if (auto* window = designer_->window()) window->setFullScreen(fullScreenAction_->checked());
        });
        fullScreenAction_->setShortcut({glw::platform::Key::F11});
        fullScreenAction_->setIcon(fged::gl::studioIcon("full-screen"));
        fullScreenAction_->setCheckable(true);
        designerMenus_ = {
            {.text = tr("&File"), .items = std::move(fileMenu)},
            {.text = tr("&Edit"), .items = {{.action = undo}, {.action = redo}}},
            {.text = tr("F&orm"), .items = {{.action = std::move(workspace.rootLayout)}, {.action = std::move(previewAction)},
                {.action = std::move(currentForm)},
                glw::MenuItem::separatorItem(), {.shortcut = tr("Delete"), .action = std::move(workspace.deleteItem)}}}
        };
        tutorialRequested_ = host.onTutorialRequested;
        tutorialSamplesRequested_ = host.onTutorialSamplesRequested;
        tabs.addTab(tr("Form Designer"), std::move(designer), false);

        auto logic = std::make_unique<DocumentPage>(logic_, std::move(attached));
        auto* page = logic.get();
        stack(*logic);
        tabs.addTab(tr("Logic"), std::move(logic), false);

        auto options = editorOptions();
        options.onProjectBrowserRequested = std::move(browseRequested);
        options.onExtensionsRequested = host.onExtensionsRequested;
        options.onTutorialRequested = host.onTutorialRequested;
        options.onTutorialSamplesRequested = host.onTutorialSamplesRequested;
        options.wrapTutorialWorkspace = host.wrapTutorialWorkspace;
        options.embedded = fged::gl::EmbeddedHost{
            .applyScript = [this, saveRequested = std::move(saveRequested)](const fg::Script& script) {
                try {
                    auto next = snapshot(script);
                    if (!path_.empty()) {
                        next.save(path_);
                        dirty_ = false;
                    }
                    project_ = std::move(next);
                } catch (const std::exception& e) {
                    return std::string(e.what());
                }
                if (path_.empty()) {
                    dirty_ = true;
                    app_.post([keep = std::weak_ptr<int>(alive_), saveRequested] { if (!keep.expired()) saveRequested(); });
                }
                return std::string{};
            },
            .debugTarget = [this] { return previewExecutor_.lock(); },
            .editorClosed = [this] { activate(*designer_); },
            .page = page,
            .preview = fged::gl::EmbeddedPreview{
                .open = [this] { openPreview(*logic_); },
                .close = [this] { closePreview(); },
                .revealDebugger = [this] { activate(*logic_); }
            },
            .appearanceChanged = [this] { refreshDesignerMenu(); }
        };
        editor_ = std::make_unique<fged::gl::Studio>(app_, runtime_, std::move(options));
        editor_->document().prepareExtensions = [this](const fg::Script& script) {
            closePreview();
            fg::extensions::activate(runtime_, script, packages_, true);
            pluginForms_ = PluginForms(runtime_, packages_);
            refreshDesigner_();
        };
        editor_->document().updateExtensions = [this](fg::Script& script) {
            script.extensions = snapshot(script).logic.extensions;
        };
        rebuildChoices();
        editor_->document().literalChoices = [this](const std::string& type, const std::string& pin) {
            if (pin == "Form" && itemFormNode(type)) return &itemChoices_;
            if (pin == "Form" && type == "std.exit") return &closeChoices_;
            return pin == "Form" && (type == "form.open" || type == "form.dialog.custom") ? &choices_ : nullptr;
        };
        editor_->document().undoStateChanged.connect([this, undo, redo] {
            auto& doc = editor_->document();
            undo->setEnabled(doc.canUndo());
            redo->setEnabled(doc.canRedo());
        });
        editor_->document().setScript(project_.logic, project_.logic.name, extensionError);
        reserveReferencedIds(editor_->document().script());
        editor_->document().changed.connect([this](bool structural) {
            if (!structural) return;
            retiredBindings_.clear();
            reserveReferencedIds(editor_->document().script());
            closePreview();
        });
        refreshDesignerMenu();
        activate(*designer_);
    }

    DocumentPage& designer() const { return *designer_; }
    DocumentPage& logic() const { return *logic_; }
    fged::gl::Studio& editor() const { return *editor_; }
    const Form& form() const { return form_; }
    glw::DockArea* tutorialArea(bool designer, bool reveal, std::string_view panel) {
        auto* page = designer ? designer_ : logic_;
        if (reveal && page && page->tabs() && page->tabs()->active() != page->index()) activate(*page);
        if (designer && reveal) revealDesignerPanel(std::string(panel));
        return designer ? designerArea_ : editor_->tutorialArea();
    }
    void refreshWindowActions() {
        if (const auto* window = designer_->window()) fullScreenAction_->setChecked(window->fullScreen());
    }

    bool split() const { return designer_->window() != logic_->window(); }
    void rejoin(glw::Window* closing) {
        if (!split()) return;
        auto* page = designer_->window() == closing ? designer_ : logic_->window() == closing ? logic_ : nullptr;
        if (!page) return;
        auto* other = page == designer_ ? logic_ : designer_;
        auto& source = *page->tabs();
        auto& target = *other->tabs();
        const auto index = page->index();
        auto title = source.title(index);
        const auto insertion = page == designer_ ? size_t{0} : target.count();
        target.insertTab(insertion, std::move(title), source.removeTab(index), false);
        target.setActive(insertion);
        closing->close();
        activate(*page);
    }

    const std::string& path() const { return path_; }
    bool dirty() const { return dirty_ || editor_->document().isDirty(); }

    void save(std::string path) {
        auto next = snapshot();
        next.save(path);
        project_ = std::move(next);
        path_ = std::move(path);
        editor_->document().markSaved();
        dirty_ = false;
    }

    void saveDesignerLayout() {
        settings_.setString("dockLayout", designerArea_->saveLayout());
        std::vector<std::string> hidden;
        for (const auto& [id, panel] : hiddenDesignerPanels_) hidden.push_back(id);
        settings_.setStrings("hiddenPanels", hidden);
        rememberDesignerToolbar();
    }

    void restoreDesignerLayout() {
        const auto hidden = settings_.strings("hiddenPanels");
        for (const auto& id : hidden)
            if (designerPanelActions_.contains(id)) designerArea_->closePanel(id);
        const auto layout = settings_.string("dockLayout");
        if (!layout.empty()) designerArea_->restoreLayout(layout);
        restoreDesignerToolbar();
        designerArea_->setOnPanelClosing([this](const std::string& id) {
            if (id == "form-toolbar") rememberDesignerToolbar();
        });
    }

private:
    void revealDesignerPanel(const std::string& id) {
        if (auto panel = hiddenDesignerPanels_.extract(id); !panel.empty()) {
            designerArea_->reopenPanel(std::move(panel.mapped()));
            if (id == "form-toolbar") restoreDesignerToolbar();
            designerPanelActions_.at(id)->setChecked(true);
        }
    }

    void makeDesignerPanelActions() {
        for (const auto& tool : designerTools) {
            const std::string id = tool.id;
            auto toggle = std::make_shared<glw::Action>(tr(tool.title), [this, id] {
                if (designerArea_->tabsOf(id)) designerArea_->closePanel(id);
                else revealDesignerPanel(id);
            });
            toggle->setCheckable(true);
            toggle->setChecked(true);
            toggle->setIcon(fged::gl::studioIcon(tool.icon));
            designerPanelActions_.emplace(id, std::move(toggle));
        }
        designerArea_->setOnPanelClosed([this](glw::DockPanel panel) {
            const auto id = panel.id;
            const auto toggle = designerPanelActions_.find(id);
            if (toggle == designerPanelActions_.end()) return;
            toggle->second->setChecked(false);
            hiddenDesignerPanels_.insert_or_assign(id, std::move(panel));
        });
    }

    void refreshDesignerMenu() {
        std::vector<glw::MenuItem> panels;
        for (const auto& tool : designerTools) panels.push_back({.action = designerPanelActions_.at(tool.id)});
        std::vector<glw::MenuItem> view{{.action = fullScreenAction_}, {.text = tr("Panels"), .items = std::move(panels)},
                                        glw::MenuItem::separatorItem()};
        auto appearance = editor_->appearanceMenu();
        view.insert(view.end(), std::make_move_iterator(appearance.begin()), std::make_move_iterator(appearance.end()));
        auto menus = designerMenus_;
        menus.push_back({.text = tr("&View"), .items = std::move(view)});
        std::vector<glw::MenuItem> help;
        if (tutorialRequested_) help.push_back({.text = tr("Tutorials"), .onTriggered = tutorialRequested_,
                                                .icon = fged::gl::studioIcon("tutorials")});
        if (tutorialSamplesRequested_) help.push_back({.text = tr("Tutorial Samples"), .onTriggered = [this] {
            tutorialSamplesRequested_(*designerArea_);
        }, .icon = fged::gl::studioIcon("tutorial-samples")});
        if (!help.empty()) menus.push_back({.text = tr("&Help"), .items = std::move(help)});
        designer_->setMenus(std::move(menus));
    }

    void rememberDesignerToolbar() {
        auto* tabs = designerArea_->tabsOf("form-toolbar");
        if (!tabs) return;
        const auto* bar = tabs->panelContent(*tabs->indexOf("form-toolbar"));
        settings_.setNumber("toolbarWidth", bar->size().width);
        settings_.setNumber("toolbarHeight", bar->size().height);
        const auto* floating = tabs->area()->floating() ? tabs->area() : nullptr;
        settings_.setString("toolbarFloatingLayout", floating ? floating->saveLayout() : std::string{});
        if (floating && floating->root()) {
            const auto* root = floating->root();
            const auto position = app_.docking().windowPosition(*root);
            settings_.setNumber("toolbarX", position.x);
            settings_.setNumber("toolbarY", position.y);
            settings_.setNumber("toolbarWindowWidth", root->size().width);
            settings_.setNumber("toolbarWindowHeight", root->size().height);
        }
    }

    void restoreDesignerToolbar() {
        auto& area = *designerArea_;
        if (!area.tabsOf("form-toolbar")) return;
        const auto number = [this](const char* name, double fallback = 0) {
            return static_cast<float>(settings_.number(name, fallback));
        };
        const auto floating = settings_.string("toolbarFloatingLayout");
        if (!floating.empty())
            area.restoreFloating(floating, {number("toolbarX"), number("toolbarY")},
                {std::clamp(number("toolbarWindowWidth", 640), 32.0f, 65535.0f),
                 std::clamp(number("toolbarWindowHeight", 100), 32.0f, 65535.0f)});
        if (auto* tabs = area.tabsOf("form-toolbar"); tabs && !tabs->area()->floating()) {
            auto* bar = tabs->panelContent(*tabs->indexOf("form-toolbar"));
            const float width = number("toolbarWidth"), height = number("toolbarHeight");
            if (width > 0 && height > 0 && width <= 65535 && height <= 65535) {
                bar->measure({width, height});
                bar->arrange({0, 0, width, height});
            }
        }
    }

    void openPreview(DocumentPage& owner, bool currentForm = false) {
        if (!editor_->document().extensionError().empty()) return;
        if (preview_ && preview_->latest()) {
            if (editor_->runSession().state() == fged::core::RunState::Paused) editor_->runSession().resume();
            app_.docking().raiseWindow(preview_->latest()->ui());
            return;
        }
        try {
            auto project = std::make_shared<FormProject>(snapshot());
            const auto entry = currentForm ? active_ : project->startup;
            preview_ = std::make_shared<FormWindows>();
            openProjectWindow(app_, {.title = glw::LocalizedText(project->forms.at(entry).logic.name)},
                project, entry, path_, plugins_, &previewExecutor_,
                [this, alive = std::weak_ptr<int>(alive_), session = std::weak_ptr(preview_)](int) {
                    if (!alive.expired() && preview_ == session.lock()) closePreview();
                }, preview_);
            if (!editor_->attach(previewExecutor_.lock())) throw std::runtime_error("Could not attach the debugger to Preview.");
            editor_->refreshProfileTarget();
        } catch (const std::exception& e) {
            closePreview();
            glw::showMessage(owner, tr("FlowGUI Preview"), glw::LocalizedText(e.what()), {tr("Close")});
        }
    }

    void closePreview() {
        auto session = std::move(preview_);
        if (!session) return;
        auto executor = previewExecutor_.lock();
        if (executor) executor->abortAll();
        previewExecutor_.reset();
        editor_->detach();
        editor_->refreshProfileTarget();
        if (executor) executor->stop();
        session->closeAll();
    }

    void activate(DocumentPage& page) {
        page.tabs()->setActive(page.index());
        if (page.window()) app_.docking().raiseWindow(*page.root());
    }

    void reserveReferencedIds(const fg::Script& script) {
        // An undo can restore a reference that is absent from the current graph.
        for (const auto& graph : script.graphs)
            for (const auto& node : graph.nodes)
                if (const auto id = controlBindingId(node.def); !id.empty()) {
                    reservedIds_.emplace(id);
                    if (node.def.starts_with("event:")) {
                        const auto it = embeddedEvents_.find(node.def.substr(6));
                        if (it != embeddedEvents_.end() && !it->second.origin.empty()) reservedIds_.emplace(it->second.origin);
                    }
                }
    }

    template<class Resource, class Bind>
    bool updateBindings(const std::vector<Resource>& previous, const std::vector<Resource>& current, Bind bind, bool global = false) {
        const auto owner = global ? std::string{} : active_;
        auto& registry = runtime_.registry();
        bool updated = false;
        for (const auto& item : previous) {
            if (std::ranges::find(current, item.id, &Resource::id) != current.end()) continue;
            if (auto node = registry.takeHostVariable(formKey(owner, item.key()))) retiredBindings_.push_back(std::move(node));
            if (auto node = registry.takeTransientEvent(formKey(owner, item.event()))) retiredBindings_.push_back(std::move(node));
            reservedIds_.insert(formKey(owner, item.key()));
            updated = true;
        }
        for (const auto& item : current) {
            const auto label = global ? item.displayName() : title(form_, item.displayName());
            if (std::ranges::find(previous, item.id, &Resource::id) == previous.end()) {
                auto named = item;
                named.id = formKey(owner, item.id);
                bind(registry, named);
                registry.renameHostVariable(formKey(owner, item.key()), label);
                updated = true;
            } else updated |= registry.renameHostVariable(formKey(owner, item.key()), label);
        }
        return updated;
    }

    std::unordered_set<std::string> bindingDefinitions(const std::string& key, const RemovedItem& removed) const {
        const auto belongs = [&](const std::string& name) {
            const auto dot = name.find('.');
            if (dot == std::string::npos) return false;
            const auto id = name.substr(0, dot);
            const auto matches = [&](const auto& local) { return formKey(key, local) == id; };
            return std::ranges::any_of(removed.controls, matches) || std::ranges::any_of(removed.layouts, matches);
        };
        std::unordered_set<std::string> definitions;
        for (const auto* group : {&removed.controls, &removed.layouts})
            for (const auto& id : *group) definitions.insert(fg::Registry::hostVariablePrefix + formKey(key, id));
        for (const auto& [name, event] : embeddedEvents_)
            if (!event.origin.empty() && belongs(event.origin + "." + event.event)) definitions.insert("event:" + name);
        for (const auto* event : runtime_.registry().events())
            if (event->source == controlBindingSource && belongs(event->name) && runtime_.registry().isTransientEvent(event->name))
                definitions.insert("event:" + event->name);
        for (const auto* function : runtime_.registry().functions())
            if (function->source == controlBindingSource && !function->isMethod() && belongs(function->name))
                definitions.insert("fn:" + function->name);
        return definitions;
    }

    void unbind(const std::unordered_set<std::string>& definitions) {
        for (const auto& definition : definitions) {
            auto& registry = runtime_.registry();
            std::unique_ptr<fg::NodeDef> node;
            if (definition.starts_with(fg::Registry::hostVariablePrefix))
                node = registry.takeHostVariable(definition.substr(std::string_view(fg::Registry::hostVariablePrefix).size()));
            else if (definition.starts_with("event:")) node = registry.takeTransientEvent(definition.substr(6));
            else node = registry.takeFunction(definition.substr(3));
            if (node) retiredBindings_.push_back(std::move(node));
        }
    }

    // The document owns the graph history. Exchange only the design and activate its edited page.
    void swapDesign(FormProject& design, std::string& active) {
        project_.forms.at(active_) = form_;
        for (const auto& [key, form] : project_.forms)
            if (!design.forms.contains(key)) unbindForm(key, form);
        for (const auto& [key, form] : design.forms)
            if (!project_.forms.contains(key)) registerProjectForm(runtime_.registry(), key, form, design.forms.size() > 1);
        updateBindings(project_.actions, design.actions, bindAction, true);
        std::swap(project_, design);
        std::swap(project_.logic, design.logic);
        active_.swap(active);
        form_ = project_.forms.at(active_);
        rebuildChoices();
        refreshLabels();
        labelEvents();
    }

    void restored() {
        labelEvents();
        refreshDesigner_();
    }

    void rememberForm(const std::string& key) {
        closePreview();
        editor_->document().recordHostEdit("Edit Form", [this, id = active_, previous = form_]() mutable {
            closePreview();
            activateForm(id);
            unbindForm(active_, form_);
            std::swap(form_, previous);
            registerProjectForm(runtime_.registry(), active_, form_, project_.forms.size() > 1);
            restored();
        }, key.empty() ? std::string{} : active_ + "/" + key);
    }

    void remove(Form changed, const RemovedItem& removed) {
        const auto definitions = bindingDefinitions(active_, removed);
        rememberForm({});
        form_ = std::move(changed);
        unbind(definitions);
        if (!definitions.empty()) { labelEvents(); editor_->document().refresh(); }
    }

    std::string title(const Form& form, const std::string& label) const {
        return project_.forms.size() > 1 ? form.logic.name + " / " + label : label;
    }

    bool refreshActionEvents(const std::string& key, const Form& form) {
        bool changed = false;
        form.forEachControl([&](const FormItem& item) {
            if (item.control()->type != "MenuBar" && item.control()->type != "ToolBar") return;
            if (auto* def = runtime_.registry().mutableNode("event:" + formKey(key, item.id) + ".Action Triggered")) {
                const auto local = hasLocalActions(item);
                changed |= def->userCreatable != local;
                def->userCreatable = local;
            }
        });
        return changed;
    }

    void labelEvents(const Form* edited = nullptr) {
        const auto& current = edited ? *edited : form_;
        for (const auto& [id, form] : project_.forms) refreshActionEvents(id, id == active_ ? current : form);
        auto& registry = runtime_.registry();
        auto next = embeddedEvents(project_, pluginForms_, active_, &current);
        for (const auto& [name, previous] : embeddedEvents_) {
            const auto it = next.find(name);
            if (it == next.end() || it->second.parameters != previous.parameters)
                unbind({"event:" + name});
        }
        embeddedEvents_ = std::move(next);
        for (const auto& [name, event] : embeddedEvents_) {
            if (!registry.findEvent(name)) bindEmbeddedEvent(registry, name, event);
            const auto slot = name.substr(0, name.find('.'));
            const auto* variable = registry.findNode(fg::Registry::hostVariablePrefix + slot);
            if (auto* node = registry.mutableNode("event:" + name)) {
                const auto id = slot.substr(slot.rfind('/') + 1);
                auto title = variable ? variable->title : slot;
                if (variable && title != id && !title.ends_with(" / " + id)) title += " (" + id + ")";
                node->title = title + " / " + event.label + "." + event.event;
            }
        }
        for (const auto* event : registry.events()) {
            const auto& name = event->name;
            const auto dot = name.rfind('.');
            if (dot == name.npos) continue;
            const auto receiver = name.substr(0, dot);
            std::string title;
            if (const auto* ref = registry.findNode(fg::Registry::hostVariablePrefix + receiver))
                title = ref->title;
            else if (receiver == "Form" || receiver.ends_with("/Form")) {
                const auto key = receiver == "Form" ? "F1" : receiver.substr(0, receiver.find('/'));
                if (auto it = project_.forms.find(key); it != project_.forms.end()) title = it->second.logic.name;
            }
            if (!title.empty())
                if (auto* def = registry.mutableNode("event:" + name)) def->title = title + name.substr(dot);
        }
    }

    void refreshLabels() {
        auto& reg = runtime_.registry();
        for (const auto& [key, form] : project_.forms) {
            form.forEachItem([&](const FormItem& item) {
                reg.renameHostVariable(formKey(key, item.id), title(form, item.displayTitle().empty() ? item.id : item.displayTitle()));
            });
            for (const auto& timer : form.timers) reg.renameHostVariable(formKey(key, timer.key()), title(form, timer.displayName()));
        }
    }

    void unbindForm(const std::string& key, const Form& form) {
        RemovedItem all;
        form.forEachItem([&](const FormItem& item) { all.controls.push_back(item.id); });
        unbind(bindingDefinitions(key, all));
        for (const auto& timer : form.timers)
            unbind({fg::Registry::hostVariablePrefix + formKey(key, timer.key()), "event:" + formKey(key, timer.event())});
        unbind({"event:" + formKey(key, "Form.Opened"), "event:" + formKey(key, "Form.Closed"), "event:" + formKey(key, "Form.Message")});
    }

    void rebuildChoices() {
        choices_.clear();
        for (const auto& [id, form] : project_.forms)
            choices_.emplace_back("form:" + id, form.logic.name);
        itemChoices_ = choices_;
        itemChoices_.insert(itemChoices_.begin(), {"", app_.context().translator.resolve(tr("Text"))});
        closeChoices_ = choices_;
        closeChoices_.insert(closeChoices_.begin(), {"", app_.context().translator.resolve(tr("Current Form"))});
    }

    void activateForm(const std::string& id) {
        if (id == active_ || !project_.forms.contains(id)) return;
        project_.forms.at(active_) = form_;
        active_ = id;
        form_ = project_.forms.at(active_);
    }

    FormProject snapshot() const { return snapshot(editor_->document().script()); }
    FormProject snapshot(const fg::Script& script) const {
        auto project = project_;
        project.logic = script;
        project.forms.at(active_) = form_;
        fg::extensions::updateRequirements(project.logic, runtime_.registry(), packages_, pluginForms_.providers(project),
                                           !editor_->document().extensionError().empty());
        auto& form = project.forms.at(project.startup);
        // Preserve declared requirements, including plugins that only supply types.
        for (const auto& plugin : runtime_.loadedPlugins()) {
            if (std::ranges::any_of(packages_, [&](const auto& package) { return package.provides(plugin); })) continue;
            if (std::ranges::find(form.requiredPlugins, plugin) != form.requiredPlugins.end()) continue;
            const auto usesPlugin = [&](const fg::Graph& graph) {
                return std::ranges::any_of(graph.nodes, [&](const fg::Node& node) {
                    const auto* definition = runtime_.registry().findNode(node.def);
                    return definition && definition->source == plugin;
                });
            };
            if (std::ranges::any_of(script.graphs, usesPlugin)) form.requiredPlugins.push_back(plugin);
        }
        return project;
    }

    void showEvent(const std::string& id, const std::string& event) {
        const auto definition = "event:" + formKey(active_, id + "." + event);
        auto& doc = editor_->document();
        activate(*logic_);
        for (const auto& graph : doc.script().graphs) {
            for (const auto& node : graph.nodes) {
                if (node.def == definition) {
                    editor_->focusNode(graph.name, node.id);
                    return;
                }
            }
        }
        const auto timer = std::ranges::find_if(form_.timers, [&](const FormTimer& timer) { return timer.key() == id; });
        auto label = timer == form_.timers.end() ? id : timer->displayName();
        if (auto it = embeddedEvents_.find(definition.substr(6)); it != embeddedEvents_.end())
            label += " / " + it->second.control + " " + it->second.event;
        const auto action = std::ranges::find(project_.actions, id, &FormAction::key);
        const auto name = doc.script().uniqueGraphName(action != project_.actions.end() ? action->displayName() : title(form_, label));
        fg::NodeId entry = 0;
        doc.edit("Add event handler", [&](fg::Script& script) { entry = script.addEventGraph(name).addNode(definition).id; });
        editor_->focusNode(name, entry);
    }

    glw::Application& app_;
    glw::Settings& settings_;
    fg::extensions::Packages packages_;
    PluginForms pluginForms_;
    EmbeddedEvents embeddedEvents_;
    FormProject project_;
    std::string active_;
    fged::core::Document::Choices choices_, closeChoices_, itemChoices_;
    Form form_;
    std::string path_;
    std::string plugins_;
    bool dirty_ = false;
    DocumentPage* designer_ = nullptr;
    DocumentPage* logic_ = nullptr;
    fg::Runtime runtime_;
    std::unordered_set<std::string> reservedIds_;
    std::vector<std::unique_ptr<fg::NodeDef>> retiredBindings_;
    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
    std::unique_ptr<fged::gl::Studio> editor_;
    glw::DockArea* designerArea_ = nullptr;
    std::vector<glw::MenuItem> designerMenus_;
    Continuation refreshDesigner_;
    Continuation tutorialRequested_;
    std::function<void(glw::Widget&)> tutorialSamplesRequested_;
    std::map<std::string, glw::DockPanel> hiddenDesignerPanels_;
    std::map<std::string, std::shared_ptr<glw::Action>> designerPanelActions_;
    std::shared_ptr<glw::Action> fullScreenAction_;
    std::shared_ptr<FormWindows> preview_;
    std::weak_ptr<fg::AsyncExecutor> previewExecutor_;
};
}

class FormWorkspace::Impl {
public:
    Impl(glw::Application& app, const std::string& path, std::string plugins, FormWorkspaceOptions options)
        : app_(app), plugins_(std::move(plugins)), options_(std::move(options)) {
        auto form = path.empty() ? FormProject::blank() : FormProject::load(path, standardControls());
        const auto editor = editorOptions();
        fged::gl::applyStudioPreferences(app_, editor);
        const auto folder = app_.platform().preferencesFolder(editor.organization, editor.settingsName);
        if (!folder.empty()) {
            settings_.setPath(folder + "designer.json");
            settings_.load();
        }
        if (!settings_.contains("dockLayout")) {
            settings_.setString("dockLayout", designerLayout);
            if (!settings_.contains("toolbarWidth")) settings_.setNumber("toolbarWidth", 875.888);
            if (!settings_.contains("toolbarHeight")) settings_.setNumber("toolbarHeight", 40.6);
        }
        const auto width = settings_.number("windowWidth", normalSize_.width);
        const auto height = settings_.number("windowHeight", normalSize_.height);
        if (width >= 1 && width <= 65535 && height >= 1 && height <= 65535)
            normalSize_ = {static_cast<float>(width), static_cast<float>(height)};
        maximized_ = settings_.boolean("windowMaximized");
        fullScreen_ = settings_.boolean("windowFullscreen");
        auto tabs = std::make_unique<glw::MajorTabs>();
        auto* group = tabs.get();
        auto strip = group->makeStrip();
        auto& window = app_.openWindow({.title = tr("FlowStudio"), .size = normalSize_}, std::move(tabs));
        window.frame()->titleBar().setCenter(std::move(strip));
        try {
            setDocument(std::move(form), path, *group, options_.initialExtensionError);
        } catch (...) {
            window.close();
            throw;
        }
        if (maximized_ && window.windowState() != glw::platform::WindowState::Maximized)
            window.toggleMaximizeWindow();
        if (fullScreen_) window.setFullScreen(true);
        const auto quit = [this, alive = std::weak_ptr(alive_)] {
            if (alive.expired()) return true;
            requestQuit();
            return false;
        };
        app_.setOnQuitRequested(quit);
        app_.setOnQuitting([this, alive = std::weak_ptr(alive_)] {
            if (!alive.expired()) saveWindow();
        });
        updateWindows();
    }

    glw::Window& window() const { return *document_->designer().window(); }
    fged::gl::Studio& logic() const { return document_->editor(); }
    const Form& form() const { return document_->form(); }
    glw::DockArea* tutorialArea(bool designer, bool reveal, std::string_view panel) { return document_->tutorialArea(designer, reveal, panel); }
    void whenReadyToLeave(Continuation then) {
        whenSaved([this, then = std::move(then)] {
            saveWindow();
            then();
        });
    }

private:
    static glw::MenuItem command(glw::LocalizedText label, Continuation run, glw::Shortcut shortcut, const char* icon) {
        auto action = std::make_shared<glw::Action>(std::move(label), std::move(run));
        action->setShortcut(shortcut);
        action->setIcon(fged::gl::studioIcon(icon));
        return {.action = std::move(action)};
    }

    std::vector<glw::MenuItem> fileMenu(glw::ToolBar& toolbar) {
        using glw::platform::Key;
        using glw::platform::KeyModifiers;
        using glw::platform::shortcutModifier;
        const auto withButton = [&](const char* label, Continuation run, Key key, const char* icon) {
            auto item = command(tr(label), std::move(run), {key, shortcutModifier}, icon);
            toolbar.addAction(item.action);
            return item;
        };
        std::vector<glw::MenuItem> items{
            withButton("New Project", [this] {
                whenSaved([this] { setDocument(FormProject::blank(), {}); });
            }, Key::N, "new"),
            withButton("Open", [this] { whenSaved([this] { open(); }); }, Key::O, "open"),
            glw::MenuItem::separatorItem(),
            withButton("Save", [this] { save({}); }, Key::S, "save"),
            command(tr("Save As"), [this] { chooseSave({}); }, {Key::S, shortcutModifier | KeyModifiers::Shift}, "save-as"),
            glw::MenuItem::separatorItem()
        };
        if (options_.onExtensionsRequested)
            items.push_back(command(tr("Extensions…"), [this] { options_.onExtensionsRequested(document_->designer()); },
                                    {}, "extensions"));
        if (options_.onProjectBrowserRequested) {
            auto browser = command(tr("Project Browser…"), [this] { requestBrowser(); },
                                   {Key::O, shortcutModifier | KeyModifiers::Shift}, "project-browser");
            toolbar.addAction(browser.action);
            items.push_back(std::move(browser));
        }
        items.push_back(command(tr("Quit"), [this] { requestQuit(); }, {Key::Q, shortcutModifier}, "exit"));
        return items;
    }

    void requestQuit() { whenSaved([this] { app_.quit(); }); }
    void requestBrowser() {
        whenReadyToLeave(options_.onProjectBrowserRequested);
    }

    void setDocument(FormProject form, const std::string& path, glw::MajorTabs& tabs, const std::string& extensionError = {}) {
        if (document_) document_->saveDesignerLayout();
        auto next = std::make_unique<DocumentSession>(std::move(form), path, app_, plugins_, settings_);
        Continuation browse;
        if (options_.onProjectBrowserRequested) browse = [this] { requestBrowser(); };
        auto toolbar = std::make_unique<glw::ToolBar>();
        toolbar->setButtonSizes(34.0f, 22.0f);
        auto menu = fileMenu(*toolbar);
        next->attach(tabs, [this, alive = std::weak_ptr<int>(alive_)] {
            // A page may be attaching during construction of a tear-off window.
            app_.post([this, alive] { if (!alive.expired()) updateWindows(); });
        }, [this] { save({}); }, std::move(browse), std::move(menu), std::move(toolbar), options_, extensionError);
        if (document_ && options_.onDocumentReplacing) options_.onDocumentReplacing();
        document_ = std::move(next);
        document_->restoreDesignerLayout();
        const auto layout = [this] {
            document_->refreshWindowActions();
            rememberWindow();
        };
        document_->designer().setOnLayout(layout);
        document_->logic().setOnLayout(layout);
        updateWindows();
        if (!path.empty() && options_.onProjectPath) options_.onProjectPath(path);
    }

    void setDocument(FormProject form, const std::string& path, std::string extensionError = {}) {
        // The page owns the actions that request a new document. Keep it alive until input dispatch has ended.
        app_.post([this, alive = std::weak_ptr<int>(alive_), form = std::move(form), path, extensionError = std::move(extensionError)]() mutable {
            if (alive.expired()) return;
            try { setDocument(std::move(form), path, *document_->designer().tabs(), extensionError); }
            catch (const std::exception& e) {
                if (extensionError.empty() && !path.empty() && options_.onOpenFailed && options_.onOpenFailed(path, [this, alive, path](std::string reason) {
                        if (!alive.expired()) openFile(path, std::move(reason));
                    })) return;
                warn(e.what());
            }
        });
    }

    void updateWindows() {
        if (!document_) return;
        document_->refreshWindowActions();
        auto* designerWindow = document_->designer().window();
        auto* logicWindow = document_->logic().window();
        for (auto* view : {designerWindow, logicWindow}) {
            if (!view) continue;
            view->setOnCloseRequested([this, alive = std::weak_ptr<int>(alive_), view] {
                if (alive.expired()) return true;
                if (document_->split()) {
                    app_.post([this, alive, view] {
                        if (!alive.expired()) document_->rejoin(view);
                    });
                } else {
                    requestQuit();
                }
                return false;
            });
        }
        auto file = document_->path().empty() ? std::string("Untitled") : fg::file::utf8(fg::file::path(document_->path()).filename());
        if (!logic().document().extensionError().empty())
            file += " (" + app_.translator().resolve(tr("Missing extensions")) + ")";
        if (designerWindow) designerWindow->setTitle(tr("{file} - FlowStudio · Form Designer").arg("file", file));
        if (logicWindow && logicWindow != designerWindow) logicWindow->setTitle(tr("{file} - FlowStudio · Logic").arg("file", file));
    }

    void rememberWindow() {
        if (!document_ || document_->split()) return;
        auto* window = document_->designer().window();
        if (!window || window->windowState() == glw::platform::WindowState::Minimized) return;
        fullScreen_ = window->fullScreen();
        if (fullScreen_) return;
        maximized_ = window->windowState() == glw::platform::WindowState::Maximized;
        const auto size = window->ui().size();
        if (!maximized_ && size.width > 0 && size.height > 0) normalSize_ = size;
    }

    void saveWindow() {
        if (settings_.path().empty()) return;
        rememberWindow();
        if (document_) document_->saveDesignerLayout();
        settings_.setNumber("windowWidth", normalSize_.width);
        settings_.setNumber("windowHeight", normalSize_.height);
        settings_.setBoolean("windowMaximized", maximized_);
        settings_.setBoolean("windowFullscreen", fullScreen_);
        if (settings_.isDirty()) settings_.save();
    }

    void warn(const std::string& error) {
        glw::showMessage(document_->designer(), tr("FlowGUI Designer"), glw::LocalizedText(error), {tr("Close")});
    }

    void openFile(const std::string& path, std::string extensionError = {}) {
        try { setDocument(FormProject::load(path, standardControls()), path, std::move(extensionError)); }
        catch (const std::exception& e) { warn(e.what()); }
    }

    void open() {
        app_.showFileDialog({.kind = glw::platform::FileDialogKind::Open, .title = app_.translator().resolve(tr("Open Form")),
                             .location = document_->path(), .filters = {{app_.translator().resolve(tr("FlowGUI forms")), "flowui"}}},
            [this, alive = std::weak_ptr<int>(alive_)](glw::platform::FileDialogResult result) {
                if (alive.expired()) return;
                if (result.failed()) { warn(result.error); return; }
                if (result.files.empty()) return;
                openFile(result.files.front());
            }, &window());
    }

    void chooseSave(Continuation then) {
        app_.showFileDialog({.kind = glw::platform::FileDialogKind::Save, .title = app_.translator().resolve(tr("Save Form")),
                             .location = document_->path().empty() ? "Form.flowui" : document_->path(),
                             .filters = {{app_.translator().resolve(tr("FlowGUI forms")), "flowui"}}},
            [this, alive = std::weak_ptr<int>(alive_), then = std::move(then)](glw::platform::FileDialogResult result) {
                if (alive.expired()) return;
                if (result.failed()) { warn(result.error); return; }
                if (result.files.empty()) return;
                auto path = result.files.front();
                if (fg::file::path(path).extension().empty()) path += ".flowui";
                saveTo(std::move(path), then);
            }, &window());
    }

    void save(Continuation then) {
        if (document_->path().empty()) chooseSave(std::move(then));
        else saveTo(document_->path(), then);
    }

    void saveTo(std::string path, const Continuation& then) {
        try {
            document_->save(std::move(path));
            updateWindows();
            if (options_.onProjectPath) options_.onProjectPath(document_->path());
        } catch (const std::exception& e) { warn(e.what()); return; }
        if (then) then();
    }

    void whenSaved(Continuation then) {
        if (!document_->dirty()) { then(); return; }
        glw::showMessage(document_->designer(), tr("Save the changes?"), tr("Save all forms and their logic before closing the project."),
            {tr("Save"), tr("Don't Save"), tr("Cancel")}, [this, alive = std::weak_ptr<int>(alive_), then = std::move(then)](auto choice) {
                if (alive.expired()) return;
                if (choice == 0u) save(then);
                else if (choice == 1u) then();
            });
    }

    glw::Application& app_;
    std::string plugins_;
    FormWorkspaceOptions options_;
    glw::Settings settings_;
    glw::Size normalSize_{1140, 760};
    bool maximized_ = false;
    bool fullScreen_ = false;
    std::unique_ptr<DocumentSession> document_;
    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

FormWorkspace::FormWorkspace(glw::Application& app, const std::string& path, std::string plugins, FormWorkspaceOptions options)
    : impl_(std::make_unique<Impl>(app, path, std::move(plugins), std::move(options))) {}

FormWorkspace::~FormWorkspace() = default;
glw::Window& FormWorkspace::window() const { return impl_->window(); }
fged::gl::Studio& FormWorkspace::logic() const { return impl_->logic(); }
const Form& FormWorkspace::form() const { return impl_->form(); }
glw::DockArea* FormWorkspace::tutorialArea(bool designer, bool reveal, std::string_view panel) { return impl_->tutorialArea(designer, reveal, panel); }
void FormWorkspace::whenReadyToLeave(std::function<void()> then) { impl_->whenReadyToLeave(std::move(then)); }
}
