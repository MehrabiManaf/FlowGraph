// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <FlowGraph/Runtime.hpp>
#include <GLWidgets/Widgets/Docking.hpp>
#include <GLWidgets/Platform/Platform.hpp>
#include <GLWidgets/Widgets/ScrollArea.hpp>
#include <GLWidgets/Widgets/Widget.hpp>
#include <GLWidgets/Widgets/Theme.hpp>
#include <atomic>
#include <map>
#include <memory>
#include <optional>
#include <variant>
namespace glw { class Application; class Window; struct WindowOptions; }
namespace flowgui {
struct Cell {
    int row = 0, column = 0;
    bool operator==(const Cell&) const = default;
};

struct Control {
    std::string type;
    fg::Json properties = fg::Json::object();
};

enum class LayoutKind { Grid, Horizontal, Vertical, Tabs };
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
struct FormBindings {
    using ChartPalette = decltype(glw::ChartStyle::series);
    std::map<std::string, fg::Value, std::less<>> controls;
    std::map<std::string, fg::Value, std::less<>> timers;
    std::atomic<std::shared_ptr<const ChartPalette>> chartPalette;
    using Answer = std::function<void(std::optional<std::size_t>, std::string)>;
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
    void bind(fg::Registry& reg, const FormItem& item, glw::Widget* widget = nullptr, const UiDispatch& dispatch = {}) const;
};
using ControlCatalog = std::vector<ControlType>;
const ControlCatalog& standardControls();
const ControlType& findControl(const ControlCatalog&, const std::string& type);
bool validColor(std::string_view text, bool chartColor);
glw::Icon resourceIcon(const fg::Json& resource);
void registerFormNodes(fg::Registry&);
void bindItem(fg::Registry&, const FormItem&, glw::Widget* widget = nullptr, const UiDispatch& dispatch = {}, FormBindings* bindings = nullptr);
void bindTimer(fg::Registry&, const FormTimer&);
struct Form {
    static constexpr int maxTracks = 64;
    static constexpr int maxItems = maxTracks * maxTracks;
    static constexpr int maxDepth = 32;
    static constexpr std::size_t maxTimers = 256;
    FormLayout root;
    fg::Script logic;
    std::vector<std::string> requiredPlugins;
    std::vector<FormTimer> timers;
    std::optional<glw::ColorScheme> colors;
    std::optional<glw::ThemeStyle> style;
    static Form blank();
    static Form load(const std::string& path, const ControlCatalog& catalog);
    void save(const std::string& path) const;
    FormItem* find(const std::string& id);
    const FormItem* find(const std::string& id) const;
    FormLayout* layout(const std::string& id);
    const FormLayout* parentLayout(const std::string& id) const;
    const FormLayout* layout(const std::string& id) const;
    std::optional<LayoutKind> parentLayoutKind(const std::string& id) const;
    void forEachControl(const std::function<void(const FormItem&)>& visitor) const;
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
