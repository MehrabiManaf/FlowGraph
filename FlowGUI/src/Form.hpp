// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <FlowGraph/Runtime.hpp>
#include <GLWidgets/Widgets/Docking.hpp>
#include <GLWidgets/Widgets/Action.hpp>
#include <GLWidgets/Platform/Platform.hpp>
#include <GLWidgets/Widgets/ScrollArea.hpp>
#include <GLWidgets/Widgets/Widget.hpp>
#include <GLWidgets/Widgets/Theme.hpp>
#include <atomic>
#include <map>
#include <memory>
#include <optional>
#include <variant>
namespace glw { class Action; class Application; class Window; struct WindowOptions; }
namespace flowgui {
struct Cell {
    int row = 0, column = 0;
    bool operator==(const Cell&) const = default;
};

class FormFonts;
struct Control {
    std::string type;
    fg::Json properties = fg::Json::object();
    std::shared_ptr<const std::string> fontData{};
    std::map<std::size_t, std::shared_ptr<const std::string>> rangeFonts{};
    std::string textStyle{};
    void inheritStyle(std::string name);
    Control styleSnapshot() const;
};

enum class LayoutKind { Grid, Horizontal, Vertical, Overlay, Tabs, Splitter };
inline bool hasPages(LayoutKind kind) {
    return kind == LayoutKind::Tabs || kind == LayoutKind::Splitter;
}
inline constexpr float automaticWeight = -1;
inline constexpr int maxLayoutWeight = 1000;
inline float trackWeight(const std::vector<float>& weights, std::size_t index) {
    return index < weights.size() ? weights[index] : automaticWeight;
}
struct FormItem;

struct DockPlacement {
    glw::DockSide side = glw::DockSide::End;
    float share = 0.25f;
    bool closable = true;
    bool tabBarHidden = false;
};

struct ScrollSettings {
    glw::ScrollBarPolicy horizontal = glw::ScrollBarPolicy::Never;
    glw::ScrollBarPolicy vertical = glw::ScrollBarPolicy::Auto;
};

struct FormLayout {
    static constexpr int maxMargin = 4096;
    static constexpr float defaultSpacing = 5.0f;
    static constexpr float defaultMargin = 5.0f;
    LayoutKind kind = LayoutKind::Grid;
    int rows = 2, columns = 2;
    glw::Insets margins = glw::Insets::all(defaultMargin);
    std::vector<float> rowWeights, columnWeights;
    std::vector<FormItem> items;
    float spacing = defaultSpacing;
    glw::Alignment stackAlignment = glw::Alignment::Start;
    std::vector<float> rowSizes, columnSizes;
    std::vector<FormItem> docks;
    std::string initialTab;
    std::optional<ScrollSettings> scroll;
    std::optional<bool> panelExpanded; // present for a CollapsiblePanel
    bool splitVertically = false;
    bool groupBox = false;
    bool showTitle = true;
    bool showTabs = true;
    const FormItem* itemAt(Cell cell) const;
    bool contains(Cell cell) const;
    bool canPlace(Cell cell, int rowSpan, int columnSpan, const FormItem* except = nullptr) const;
    void setKind(LayoutKind kind);
};

enum class SlotMode { Automatic, Content, Fixed, Fill };
struct SlotLimits {
    static constexpr float maxSize = 32768;
    float fixed = 0; // zero uses the widget's own measurement
    float minimum = 0;
    float maximum = glw::unbounded;
    float clamp(float value) const;
};

struct Placement {
    std::optional<glw::Alignment> horizontal;
    std::optional<glw::Alignment> vertical;
    glw::SizePolicy width = glw::SizePolicy::Automatic;
    glw::SizePolicy height = glw::SizePolicy::Automatic;
    float stretch = automaticWeight;
    bool visible = true;
    int rowSpan = 1, columnSpan = 1;
    SlotLimits widthLimits, heightLimits;
    glw::Insets margin{};

    SlotMode mode(bool across, LayoutKind parent) const;
    void setMode(bool across, LayoutKind parent, SlotMode mode, float value = 1);
};

struct FormItem {
    std::string id, title;
    Cell cell;
    std::variant<Control, FormLayout> content;
    Placement placement;
    std::string name;
    std::optional<DockPlacement> dock;

    const Control* control() const { return std::get_if<Control>(&content); }
    Control* control() { return std::get_if<Control>(&content); }
    const FormLayout* layout() const { return std::get_if<FormLayout>(&content); }
    FormLayout* layout() { return std::get_if<FormLayout>(&content); }
    const std::string& displayTitle() const;
};

struct DropLocation {
    std::string container; // empty for the root layout
    Cell cell;
    size_t index = 0;     // insertion point for a horizontal or vertical layout
    std::optional<glw::DockSide> dockSide;
    bool operator==(const DropLocation&) const = default;
};

struct RemovedItem {
    std::string parent;
    std::vector<std::string> controls;
    std::vector<std::string> layouts;
};

using FormEvent = std::function<void(std::string_view, std::vector<fg::Value>)>;
using UiDispatch = std::function<void(std::function<void()>)>;
struct FormAction {
    std::string id;
    fg::Json settings = fg::Json::object();
    std::string key() const { return "Action." + id; }
    std::string event() const { return key() + ".Triggered"; }
    std::string displayName() const {
        const auto text = glw::withoutMnemonic(settings["text"].asString());
        return text.empty() ? id : text;
    }
};
std::vector<FormAction> readActions(const fg::Json& entries);
fg::Json writeActions(const std::vector<FormAction>& definitions);
using FormActions = std::map<std::string, std::shared_ptr<glw::Action>>;
FormActions makeActions(const std::vector<FormAction>& definitions, FormEvent fire = {});
struct FormTimer {
    static constexpr double minIntervalMs = 0;
    static constexpr double maxIntervalMs = 86400000;
    std::string id, name;
    double intervalMs = 1000;
    bool repeat = true;
    bool startOnOpen = false;

    std::string key() const { return "Timer." + id; }
    std::string event() const { return key() + ".Timeout"; }
    const std::string& displayName() const { return name.empty() ? id : name; }
    static bool validInterval(double milliseconds);
};
struct FormInstance;
struct FormProject;
namespace controls { struct ControlBinding; struct ItemContext; }
inline bool itemFormNode(std::string_view id) {
    return id == "m:FormListView.Add Item" || id == "m:FormTreeView.Add Node" || id == "m:FormTableView.Set Cell";
}
struct FormBindings {
    std::shared_ptr<const FormProject> project;
    std::weak_ptr<controls::ItemContext> item;
    // Owned by the UI thread, even when the VM retains references after close.
    std::vector<std::shared_ptr<controls::ControlBinding>> roots;
    void invalidateControls();
    ~FormBindings() { invalidateControls(); }
    using Answer = std::function<void(std::optional<std::size_t>, std::string)>;
    using ChartPalette = decltype(glw::ChartStyle::series);
    std::map<std::string, fg::Value, std::less<>> controls;
    std::map<std::string, fg::Value, std::less<>> timers;
    std::function<fg::Value(const std::string&)> otherControl;
    std::function<void(const fg::RunResult&)> completed;
    std::string formId;
    std::function<void(std::string, int)> closeForm;
    bool exitApplication = false; // Set and consumed only on the script thread.
    fg::Value target(const std::string& key) const;
    std::function<void(std::string, std::int64_t)> notify;
    using Opened = std::function<void(std::optional<std::size_t>, std::string, std::shared_ptr<FormInstance>)>;
    std::function<void(std::string, bool, Opened)> openForm;
    std::function<void(std::string)> sendToParent;
    std::atomic<std::shared_ptr<const ChartPalette>> chartPalette;
    std::function<void(std::string, std::string, bool, Answer)> message;
    std::function<void(glw::platform::FileDialogRequest, std::function<void(glw::platform::FileDialogResult)>)> chooseFile;
};
inline constexpr const char* controlBindingSource = "FlowGUI.HostControl";
// Each provider describes its widget and its script interface together. A null widget
// requests the authoring interface. A live widget belongs to exactly one form instance.
struct ControlType {
    struct Event {
        const char* name;
        std::vector<std::pair<std::string, std::string>> parameters;
        bool advanced = false;
    };
    struct Property {
        const char* key;
        const char* title;
        fg::Json initial;
        std::vector<const char*> choices;
        double minimum = 0, maximum = 100;
        bool advanced = false;
        int decimals = 2;
        double step = 1;
    };
    std::string type;
    std::vector<Event> events;
    std::function<std::unique_ptr<glw::Widget>(const FormItem&, FormEvent)> create;
    // An empty ID registers the reusable methods, a named ID registers compatibility nodes.
    std::function<void(fg::Registry&, const std::string&, glw::Widget*, const UiDispatch&)> operations;
    std::vector<Property> properties;
    std::function<void(glw::Widget&, const std::string&)> setTitle;
    const char* targetType = nullptr;
    const char* targetLabel = nullptr;
    std::function<fg::Value(fg::Registry&, const FormItem&, glw::Widget&, const UiDispatch&)> target;
    std::function<std::unique_ptr<glw::Widget>(const FormItem&, FormEvent, const FormActions&)> createWithActions;
    void bind(fg::Registry& reg, const FormItem& item, glw::Widget* widget = nullptr, const UiDispatch& dispatch = {}) const;
};
using ControlCatalog = std::vector<ControlType>;
const ControlCatalog& standardControls();
const ControlType& findControl(const ControlCatalog&, const std::string& type);
namespace controls { int dateEditDayLimit(const FormItem& item); }
bool validColor(std::string_view text, bool chartColor);
std::optional<glw::Color> propertyColor(std::string_view text, const glw::UiContext& ui);
glw::Icon resourceIcon(const fg::Json& resource);
void registerFormNodes(fg::Registry&, bool standalone = true);
struct Form;
fg::Script readFormLogic(const fg::Json& json, const Form* owner = nullptr);
void bindItem(fg::Registry&, const FormItem&, glw::Widget* widget = nullptr, const UiDispatch& dispatch = {}, FormBindings* bindings = nullptr);
void attachItem(fg::Registry&, const FormItem&, glw::Widget&, const UiDispatch&, FormBindings&, const std::string& key,
                FormEvent fire = {}, glw::Widget* stackContent = nullptr);
void attachAction(fg::Registry&, const std::string& key, std::shared_ptr<glw::Action>, const UiDispatch&, FormBindings&);
void bindTimer(fg::Registry&, const FormTimer&);
void bindAction(fg::Registry&, const FormAction&);
struct Form {
    static constexpr int maxTracks = 64;
    static constexpr int maxItems = maxTracks * maxTracks;
    static constexpr int maxDepth = 32;
    static constexpr std::size_t maxTimers = 256;
    FormLayout root;
    // Standalone files carry a script. Once imported, only the caption
    // remains here and FormProject owns all executable logic.
    fg::Script logic;
    std::vector<std::string> requiredPlugins;
    std::vector<FormTimer> timers;
    std::vector<FormAction> actions;
    std::optional<glw::ColorScheme> colors;
    std::optional<glw::ThemeStyle> style;
    // Logical window dimensions including the title bar. Unset keeps the host's resizable window.
    std::optional<glw::Size> fixedSize;
    static constexpr glw::Size minWindow{160, 100}, maxWindow{16384, 16384};
    static Form blank();
    static Form load(const std::string& path, const ControlCatalog& catalog);
    enum class Storage { Standalone, Project };
    static Form fromJson(const fg::Json& json, const ControlCatalog& catalog, Storage storage = Storage::Standalone,
                         FormFonts* projectFonts = nullptr);
    fg::Json toJson(Storage storage = Storage::Standalone, FormFonts* projectFonts = nullptr) const;
    void save(const std::string& path) const;
    void rebaseUserControls(const std::string& previous, const std::string& destination);
    FormItem* find(const std::string& id);
    const FormItem* find(const std::string& id) const;
    FormLayout* layout(const std::string& id);
    const FormLayout* parentLayout(const std::string& id) const;
    const FormLayout* layout(const std::string& id) const;
    std::optional<LayoutKind> parentLayoutKind(const std::string& id) const;
    void forEachControl(const std::function<void(const FormItem&)>& visitor) const;
    bool usesAction(const std::string& id) const;
    void validateActions(const std::vector<FormAction>& definitions) const;
    void remapActions(const std::map<std::string, std::string>& ids);
    void normalizeRadioGroups(const std::string& preferred = {});
    void forEachItem(const std::function<void(const FormItem&)>& visitor) const;
    const FormItem* titleBarMenu() const;
    bool canAdd(const DropLocation& to) const;
    bool canAddDock(const std::string& container) const;
    bool canMove(const std::string& id, const DropLocation& to) const;
    bool add(FormItem item, const DropLocation& to);
    bool move(const std::string& id, const DropLocation& to);
    std::optional<RemovedItem> remove(const std::string& id);
};
// Form IDs are document-local and independent of the editable window titles.
struct FormProject {
    std::map<std::string, Form> forms;
    std::vector<FormAction> actions;
    std::string startup;
    fg::Script logic;
    std::map<std::string, Control> textStyles;
    FormItem styled(const FormItem& source) const;
    static FormProject blank();
    static FormProject load(const std::string& path, const ControlCatalog& catalog);
    void save(const std::string& path) const;
    void validate() const;
    std::string add(Form form);
    std::string import(FormProject other);
    FormProject subset(const std::string& id) const;
    void erase(const std::string& id);
    bool canEmbed(const std::string& parent, const std::string& child) const;
    const Form& resolve(const std::string& source) const;
    std::string uniqueName(std::string name) const;
private:
    std::string insert(Form form);
    void absorb(const std::string& id);
    std::int64_t nextId_ = 1;
};
// Form-local IDs are qualified only at the boundary with the application script.
std::string formKey(const std::string& id, const std::string& key);
void registerProjectForm(fg::Registry&, const std::string& id, const Form&, bool qualifyTitles);
void checkProject(const FormProject&, const std::string& path, const std::string& plugins);
std::unique_ptr<glw::Widget> makeProjectView(std::shared_ptr<const FormProject>, const std::string& path,
    const std::string& plugins, UiDispatch, std::weak_ptr<fg::AsyncExecutor>* debugTarget = nullptr);
class PluginForms;
std::unique_ptr<glw::Widget> formThumbnail(const FormProject&, const std::string& id, const PluginForms* plugins = nullptr);
struct FormWindows;
glw::Window& openProjectWindow(glw::Application&, const glw::WindowOptions&, std::shared_ptr<const FormProject>,
                              const std::string& id, const std::string& path, const std::string& plugins,
                              std::weak_ptr<fg::AsyncExecutor>* debugTarget = nullptr, std::function<void(int)> onExit = {},
                              std::shared_ptr<FormWindows> windows = {});
glw::Window& openFormWindow(glw::Application&, const std::string& path, const std::string& plugins,
                           std::function<void(int)> onExit = {});
glw::Window& openFormWindow(glw::Application&, const glw::WindowOptions&, const Form&, const std::string& path,
                           const std::string& plugins, std::weak_ptr<fg::AsyncExecutor>* debugTarget = nullptr,
                           std::function<void(int)> onExit = {});
// The view owns the runtime and executor. The designer detaches before closing the view.
std::unique_ptr<glw::Widget> makeFormView(const Form&, const std::string& path, const std::string& plugins, UiDispatch dispatch,
                                        std::weak_ptr<fg::AsyncExecutor>* debugTarget = nullptr, std::function<void(int)> onExit = {});
std::vector<std::string> configureRuntime(fg::Runtime&, const std::string& path, const std::string& plugins);
void checkForm(const Form&, const std::string& path, const std::string& plugins);
}
