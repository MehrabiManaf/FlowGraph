// SPDX-License-Identifier: GPL-3.0-only
#include "Form.hpp"
#include "FormChoices.hpp"
#include "FormFonts.hpp"
#include "ControlFont.hpp"
#include "FileIo.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>
#include <sstream>
#include <utility>

namespace flowgui {
const ControlType& findControl(const ControlCatalog& catalog, const std::string& type) {
    auto it = std::ranges::find(catalog, type, &ControlType::type);
    if (it == catalog.end()) throw std::runtime_error("Missing form control provider: " + type);
    return *it;
}

float SlotLimits::clamp(float value) const {
    return std::clamp(value, std::max(1.0f, minimum), std::min(maxSize, maximum));
}

namespace {
bool stackAxis(bool across, LayoutKind parent) {
    return parent == (across ? LayoutKind::Horizontal : LayoutKind::Vertical);
}
}

SlotMode Placement::mode(bool across, LayoutKind parent) const {
    if ((across ? widthLimits : heightLimits).fixed > 0) return SlotMode::Fixed;
    const auto policy = across ? width : height;
    if (policy == glw::SizePolicy::Fixed || policy == glw::SizePolicy::Maximum) return SlotMode::Content;
    if (stackAxis(across, parent) && stretch >= 0) return stretch > 0 ? SlotMode::Fill : SlotMode::Content;
    if (policy == glw::SizePolicy::Expanding || policy == glw::SizePolicy::MinimumExpanding ||
        policy == glw::SizePolicy::Ignored) return SlotMode::Fill;
    return SlotMode::Automatic;
}

void Placement::setMode(bool across, LayoutKind parent, SlotMode sizing, float value) {
    auto& policy = across ? width : height;
    auto& limits = across ? widthLimits : heightLimits;
    limits.fixed = sizing == SlotMode::Fixed ? limits.clamp(value) : 0;
    policy = sizing == SlotMode::Automatic ? glw::SizePolicy::Automatic :
             sizing == SlotMode::Fill ? glw::SizePolicy::Expanding : glw::SizePolicy::Fixed;
    if (stackAxis(across, parent))
        stretch = sizing == SlotMode::Fill ? std::clamp(value, 0.1f, float(maxLayoutWeight)) : automaticWeight;
}

Form Form::blank() {
    Form form;
    form.root.kind = LayoutKind::Vertical;
    form.logic.name = "Untitled";
    return form;
}

namespace {
template<class T, size_t N>
T readChoice(const fg::Json& field, const std::array<FormChoice<T>, N>& choices) {
    if (field.isNull()) return choices.front().value;
    const auto key = field.asString();
    const auto choice = std::ranges::find(choices, key, &FormChoice<T>::key);
    if (choice == choices.end()) throw std::runtime_error("Invalid form layout value: " + key);
    return choice->value;
}

template<class T, size_t N>
void writeChoice(fg::Json& object, const char* field, T value, const std::array<FormChoice<T>, N>& choices) {
    if (value != choices.front().value)
        object.set(field, std::ranges::find(choices, value, &FormChoice<T>::value)->key);
}

bool validId(const std::string& id) {
    return !id.empty() && id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") == std::string::npos;
}

constexpr int formVersion = 3;

float readWeight(const fg::Json& value, float maximum = maxLayoutWeight) {
    if (value.isNull()) return automaticWeight;
    const auto weight = value.asFloat(-1);
    if (!(weight >= 0 && weight <= maximum)) throw std::runtime_error("Invalid layout track sizing.");
    return static_cast<float>(weight);
}

std::vector<float> readWeights(const fg::Json& values, int count, float maximum = maxLayoutWeight) {
    if (values.isNull()) return {};
    if (!values.isArray() || values.size() > static_cast<std::size_t>(count))
        throw std::runtime_error("Invalid grid weights.");
    std::vector<float> weights;
    for (const auto& value : values.items()) weights.push_back(readWeight(value, maximum));
    return weights;
}

void writeWeights(fg::Json& view, const char* field, const std::vector<float>& weights, int count) {
    auto end = std::min(weights.size(), static_cast<std::size_t>(count));
    while (end > 0 && weights[end - 1] == automaticWeight) --end;
    if (end == 0) return;
    auto values = fg::Json::array();
    for (std::size_t i = 0; i < end; ++i)
        values.push(weights[i] == automaticWeight ? fg::Json{} : fg::Json(double(weights[i])));
    view.set(field, std::move(values));
}

glw::Insets readMargins(const fg::Json& json, glw::Insets defaults) {
    if (json.isNull()) return defaults;
    if (!json.isObject()) throw std::runtime_error("Invalid layout margins.");
    const auto edge = [&](const char* name, float fallback) {
        const auto& field = json[name];
        if (field.isNull()) return fallback;
        const auto value = field.asFloat(-1);
        if (!(value >= 0 && value <= FormLayout::maxMargin)) throw std::runtime_error("Invalid layout margin: " + std::string(name));
        return static_cast<float>(value);
    };
    return {edge("start", defaults.start), edge("top", defaults.top), edge("end", defaults.end), edge("bottom", defaults.bottom)};
}

SlotLimits readLimits(const fg::Json& placement, bool width) {
    const auto dimension = [&](const char* key, float fallback) {
        const auto& field = placement[key];
        if (field.isNull()) return fallback;
        const double size = field.asFloat(-1);
        if (!(size >= 1 && size <= SlotLimits::maxSize)) throw std::runtime_error("Invalid slot dimension: " + std::string(key));
        return static_cast<float>(size);
    };
    SlotLimits limits{dimension(width ? "fixedWidth" : "fixedHeight", 0),
                      dimension(width ? "minWidth" : "minHeight", 0),
                      dimension(width ? "maxWidth" : "maxHeight", glw::unbounded)};
    if (limits.minimum > limits.maximum || (limits.fixed && limits.clamp(limits.fixed) != limits.fixed))
        throw std::runtime_error("Conflicting slot size limits.");
    return limits;
}

void writeLimits(fg::Json& placement, bool width, SlotLimits limits) {
    if (limits.fixed > 0) placement.set(width ? "fixedWidth" : "fixedHeight", double(limits.fixed));
    if (limits.minimum > 0) placement.set(width ? "minWidth" : "minHeight", double(limits.minimum));
    if (std::isfinite(limits.maximum)) placement.set(width ? "maxWidth" : "maxHeight", double(limits.maximum));
}

fg::Json writeMargins(glw::Insets insets) {
    auto result = fg::Json::object();
    result.set("start", double(insets.start));
    result.set("top", double(insets.top));
    result.set("end", double(insets.end));
    result.set("bottom", double(insets.bottom));
    return result;
}

struct FormReader {
    const ControlCatalog& catalog;
    FormFonts& fonts;
    std::set<std::string> ids;

    void readItems(FormLayout& layout, const fg::Json& items, int depth, bool docks = false) {
        if (!items.isArray() || depth > Form::maxDepth || items.size() > Form::maxItems)
            throw std::runtime_error("Invalid form layout items.");

        std::set<std::pair<int, int>> occupied;
        for (const auto& entry : items.items()) {
            FormItem item{.id = entry["id"].asString(), .title = entry["title"].asString()};
            item.name = entry["name"].asString();
            if (ids.size() >= Form::maxItems || !validId(item.id) || !ids.insert(item.id).second)
                throw std::runtime_error("Invalid or duplicate form item ID: " + item.id);
            if (docks) {
                const auto& share = entry["share"];
                const double initialShare = share.asFloat(0.25);
                if (!share.isNull() && (!share.isNumber() || !(initialShare >= 0.05 && initialShare <= 0.9)))
                    throw std::runtime_error("Invalid initial dock share for " + item.id);
                if (entry["layout"].isNull()) throw std::runtime_error("A dock widget needs a content layout.");
                item.dock = DockPlacement{readChoice(entry["side"], dockSides), static_cast<float>(initialShare),
                                          entry["closable"].asBool(true), entry["tabBarHidden"].asBool()};
            } else if (layout.kind == LayoutKind::Grid) {
                const auto row = entry["row"].asInt(-1);
                const auto column = entry["column"].asInt(-1);
                if (!entry["row"].isInt() || !entry["column"].isInt() ||
                    row < 0 || row >= layout.rows || column < 0 || column >= layout.columns ||
                    !occupied.emplace(static_cast<int>(row), static_cast<int>(column)).second)
                    throw std::runtime_error("Invalid or occupied cell for " + item.id);
                item.cell = {static_cast<int>(row), static_cast<int>(column)};
            }
            const auto& placement = entry["placement"];
            if (!placement.isNull() && !placement.isObject()) throw std::runtime_error("Invalid placement for " + item.id);
            item.placement = {readChoice(placement["horizontal"], alignmentChoices), readChoice(placement["vertical"], alignmentChoices),
                              readChoice(placement["width"], sizeChoices), readChoice(placement["height"], sizeChoices),
                              readWeight(placement["stretch"]), placement["visible"].asBool(true)};
            item.placement.widthLimits = readLimits(placement, true);
            item.placement.heightLimits = readLimits(placement, false);
            item.placement.margin = readMargins(placement["margin"], {});
            if (!docks && layout.kind == LayoutKind::Grid) {
                const auto span = [&](const char* field) {
                    const auto& value = placement[field];
                    if (value.isNull()) return 1;
                    if (!value.isInt() || value.asInt() < 1 || value.asInt() > Form::maxTracks)
                        throw std::runtime_error("Invalid grid span for " + item.id);
                    return static_cast<int>(value.asInt());
                };
                item.placement.rowSpan = span("rowSpan");
                item.placement.columnSpan = span("columnSpan");
                if (!layout.canPlace(item.cell, item.placement.rowSpan, item.placement.columnSpan))
                    throw std::runtime_error("Overlapping or out of bounds grid span for " + item.id);
            }
            if (const auto& child = entry["layout"]; !child.isNull()) {
                if (!entry["type"].isNull()) throw std::runtime_error("A form item cannot be both a layout and a control.");
                item.content = readLayout(child, depth + 1);
                if (item.title.find_first_not_of(" \t\n\r") == std::string::npos) item.title = item.id;
            } else {
                Control control{entry["type"].asString()};
                if (const auto& properties = entry["properties"]; properties.isObject()) control.properties = properties;
                control.textStyle = entry["textStyle"].asString();
                if (entry.has("rangeFonts")) {
                    const auto& ranges = std::as_const(control.properties)["textStyles"].items();
                    for (const auto& resource : entry["rangeFonts"].items()) {
                        const auto index = static_cast<std::size_t>(resource["index"].asInt(-1));
                        if (index >= ranges.size()) throw std::runtime_error("Invalid styled text range.");
                        control.rangeFonts[index] = fonts.resolve(resource["font"], static_cast<int>(controlFont(ranges[index]).face));
                    }
                }
                if (entry.has("fontResource"))
                    control.fontData = fonts.resolve(entry["fontResource"], static_cast<int>(controlFont(control.properties).face));
                if (control.type == "SearchField") {
                    control.type = "LineEdit";
                    control.properties.set("search", true);
                }
                findControl(catalog, control.type);
                item.content = std::move(control);
            }
            if (hasPages(layout.kind) && (!item.layout() || hasPages(item.layout()->kind)))
                throw std::runtime_error("Each page or pane needs its own content layout.");
            if (item.layout() && (item.layout()->panelExpanded || item.layout()->groupBox) && (docks || hasPages(layout.kind)))
                throw std::runtime_error("Place a panel inside the dock or page.");
            if (docks && hasPages(item.layout()->kind))
                throw std::runtime_error("Place a multi-page container inside a dock's content layout.");
            (docks ? layout.docks : layout.items).push_back(std::move(item));
        }
    }

    static void readTracks(FormLayout& result, const fg::Json& layout) {
        const auto rows = layout["rows"].isInt() ? layout["rows"].asInt() : 0;
        const auto columns = layout["columns"].isInt() ? layout["columns"].asInt() : 0;
        if (rows < 1 || rows > Form::maxTracks || columns < 1 || columns > Form::maxTracks)
            throw std::runtime_error("Invalid grid dimensions.");
        result.rows = static_cast<int>(rows);
        result.columns = static_cast<int>(columns);
        result.rowWeights = readWeights(layout["rowWeights"], result.rows);
        result.columnWeights = readWeights(layout["columnWeights"], result.columns);
        result.rowSizes = readWeights(layout["rowSizes"], result.rows, FormLayout::maxMargin);
        result.columnSizes = readWeights(layout["columnSizes"], result.columns, FormLayout::maxMargin);
    }

    FormLayout readLayout(const fg::Json& json, int depth) {
        if (!json.isObject()) throw std::runtime_error("Invalid form layout.");
        const auto kind = json["kind"].asString();
        const auto pages = std::ranges::find(pageLayouts, kind == "stacked" ? "tabs" : kind, &FormChoice<LayoutKind>::key);
        FormLayout result{.kind = pages != pageLayouts.end() ? pages->value : readChoice(json["kind"], layoutChoices)};
        if (hasPages(result.kind)) {
            if (depth == 1 || !json["docks"].isNull()) throw std::runtime_error("A multi-page container must be placed in a content layout.");
            if (result.kind == LayoutKind::Splitter) result.splitVertically = json["vertical"].asBool();
            else {
                result.initialTab = json["initialTab"].asString();
                result.showTabs = json["showTabs"].asBool(kind != "stacked");
            }
        }
        if (const auto& expanded = json["panelExpanded"]; !expanded.isNull()) {
            if (!expanded.isBool() || depth == 1 || hasPages(result.kind))
                throw std::runtime_error("A collapsible panel needs a nested content layout.");
            result.panelExpanded = expanded.asBool();
        }
        if (json["groupBox"].asBool()) {
            if (depth == 1 || hasPages(result.kind) || result.panelExpanded)
                throw std::runtime_error("A group box needs its own content layout.");
            result.groupBox = true;
            result.showTitle = json["showTitle"].asBool(true);
        }
        if (const auto& scroll = json["scroll"]; !scroll.isNull()) {
            if (!scroll.isObject() || hasPages(result.kind))
                throw std::runtime_error("A scroll area needs a content layout.");
            result.scroll.emplace();
            if (!scroll["horizontal"].isNull())
                result.scroll->horizontal = readChoice(scroll["horizontal"], scrollPolicies);
            if (!scroll["vertical"].isNull())
                result.scroll->vertical = readChoice(scroll["vertical"], scrollPolicies);
        }
        if (result.kind == LayoutKind::Grid) readTracks(result, json);
        result.margins = readMargins(json["margins"], result.margins);
        if (!json["spacing"].isNull()) result.spacing = readWeight(json["spacing"], FormLayout::maxMargin);
        result.stackAlignment = readChoice(json["stackAlignment"], stackAlignments);
        readItems(result, json["items"], depth);
        if (!json["docks"].isNull()) readItems(result, json["docks"], depth, true);
        return result;
    }
};

fg::Json writeLayout(const FormLayout& layout, FormFonts& fonts) {
    auto json = fg::Json::object();
    if (hasPages(layout.kind)) {
        json.set("kind", std::ranges::find(pageLayouts, layout.kind, &FormChoice<LayoutKind>::value)->key);
        if (layout.kind == LayoutKind::Splitter) json.set("vertical", layout.splitVertically);
        if (layout.kind == LayoutKind::Tabs && !layout.showTabs) json.set("showTabs", false);
        if (!layout.initialTab.empty()) json.set("initialTab", layout.initialTab);
    } else {
        json.set("kind", std::ranges::find(layoutChoices, layout.kind, &FormChoice<LayoutKind>::value)->key);
    }
    if (layout.groupBox) {
        json.set("groupBox", true);
        if (!layout.showTitle) json.set("showTitle", false);
    }
    if (layout.panelExpanded) json.set("panelExpanded", *layout.panelExpanded);
    if (layout.scroll) {
        auto scroll = fg::Json::object();
        if (layout.scroll->horizontal != ScrollSettings{}.horizontal)
            scroll.set("horizontal", std::ranges::find(scrollPolicies, layout.scroll->horizontal, &FormChoice<glw::ScrollBarPolicy>::value)->key);
        writeChoice(scroll, "vertical", layout.scroll->vertical, scrollPolicies);
        json.set("scroll", std::move(scroll));
    }
    if (layout.kind == LayoutKind::Grid) {
        json.set("rows", layout.rows);
        json.set("columns", layout.columns);
        writeWeights(json, "rowWeights", layout.rowWeights, layout.rows);
        writeWeights(json, "columnWeights", layout.columnWeights, layout.columns);
        writeWeights(json, "rowSizes", layout.rowSizes, layout.rows);
        writeWeights(json, "columnSizes", layout.columnSizes, layout.columns);
    }
    if (layout.spacing != FormLayout::defaultSpacing) json.set("spacing", double(layout.spacing));
    if (layout.kind != LayoutKind::Grid) writeChoice(json, "stackAlignment", layout.stackAlignment, stackAlignments);
    json.set("margins", writeMargins(layout.margins));
    auto items = fg::Json::array();
    for (const auto& item : layout.items) {
        auto entry = fg::Json::object();
        entry.set("id", item.id);
        entry.set("title", item.title);
        if (!item.name.empty()) entry.set("name", item.name);
        if (layout.kind == LayoutKind::Grid) {
            entry.set("row", item.cell.row);
            entry.set("column", item.cell.column);
        }
        auto placement = fg::Json::object();
        writeChoice(placement, "horizontal", item.placement.horizontal, alignmentChoices);
        writeChoice(placement, "vertical", item.placement.vertical, alignmentChoices);
        writeChoice(placement, "width", item.placement.width, sizeChoices);
        writeChoice(placement, "height", item.placement.height, sizeChoices);
        writeLimits(placement, true, item.placement.widthLimits);
        writeLimits(placement, false, item.placement.heightLimits);
        const auto margin = item.placement.margin;
        if (margin.horizontal() || margin.vertical()) placement.set("margin", writeMargins(margin));
        if (item.placement.stretch != automaticWeight) placement.set("stretch", double(item.placement.stretch));
        if (!item.placement.visible) placement.set("visible", false);
        if (layout.kind == LayoutKind::Grid) {
            if (item.placement.rowSpan != 1) placement.set("rowSpan", item.placement.rowSpan);
            if (item.placement.columnSpan != 1) placement.set("columnSpan", item.placement.columnSpan);
        }
        if (placement.size()) entry.set("placement", std::move(placement));
        if (const auto* control = item.control()) {
            entry.set("type", control->type);
            if (!control->textStyle.empty()) entry.set("textStyle", control->textStyle);
            if (!control->rangeFonts.empty()) {
                auto resources = fg::Json::array();
                for (const auto& [index, data] : control->rangeFonts) {
                    auto resource = fg::Json::object();
                    resource.set("index", static_cast<std::int64_t>(index));
                    resource.set("font", fonts.include(data));
                    resources.push(std::move(resource));
                }
                entry.set("rangeFonts", std::move(resources));
            }
            if (control->fontData) entry.set("fontResource", fonts.include(control->fontData));
            if (control->properties.size()) entry.set("properties", control->properties);
        } else {
            entry.set("layout", writeLayout(*item.layout(), fonts));
        }
        items.push(std::move(entry));
    }
    json.set("items", std::move(items));
    if (!layout.docks.empty()) {
        auto docks = fg::Json::array();
        for (const auto& item : layout.docks) {
            auto entry = fg::Json::object();
            entry.set("id", item.id);
            entry.set("title", item.title);
            if (!item.name.empty()) entry.set("name", item.name);
            writeChoice(entry, "side", item.dock->side, dockSides);
            entry.set("share", double(item.dock->share));
            entry.set("closable", item.dock->closable);
            if (item.dock->tabBarHidden) entry.set("tabBarHidden", true);
            if (!item.placement.visible) {
                auto placement = fg::Json::object();
                placement.set("visible", false);
                entry.set("placement", std::move(placement));
            }
            entry.set("layout", writeLayout(*item.layout(), fonts));
            docks.push(std::move(entry));
        }
        json.set("docks", std::move(docks));
    }
    return json;
}

struct ItemLocation {
    const FormLayout* parent = nullptr;
    size_t index = 0;
    int depth = 0;
    const FormItem* owner = nullptr;
    bool dock = false;
    const FormItem* item() const { return parent ? &(dock ? parent->docks : parent->items)[index] : nullptr; }
};

ItemLocation locate(const FormLayout& layout, const std::string& id, int depth = 1, const FormItem* owner = nullptr) {
    for (const bool docks : {false, true}) {
        const auto& items = docks ? layout.docks : layout.items;
        for (size_t i = 0; i < items.size(); ++i) {
            const auto& item = items[i];
            if (item.id == id) return {&layout, i, depth, owner, docks};
            if (auto* nested = item.layout()) {
                const auto found = locate(*nested, id, depth + 1, &item);
                if (found.parent) return found;
            }
        }
    }
    return {};
}

struct LayoutExtent {
    int count = 0;
    int depth = 1;
};

LayoutExtent extent(const FormLayout& layout) {
    LayoutExtent result;
    for (const auto* items : {&layout.items, &layout.docks}) {
        for (const auto& item : *items) {
            ++result.count;
            if (const auto* nested = item.layout()) {
                const auto children = extent(*nested);
                result.count += children.count;
                result.depth = std::max(result.depth, children.depth + 1);
            }
        }
    }
    return result;
}

void visitControls(auto& layout, const auto& visitor) {
    for (auto& item : layout.items) {
        if (auto* nested = item.layout()) visitControls(*nested, visitor);
        else visitor(item);
    }
    for (auto& dock : layout.docks) visitControls(*dock.layout(), visitor);
}

void visitItems(const FormLayout& layout, const std::function<void(const FormItem&)>& visitor) {
    for (const auto* items : {&layout.items, &layout.docks}) {
        for (const auto& item : *items) {
            visitor(item);
            if (const auto* nested = item.layout()) visitItems(*nested, visitor);
        }
    }
}

bool validDestination(const FormLayout& layout, const DropLocation& to) {
    return layout.kind == LayoutKind::Grid ? layout.contains(to.cell) : to.index <= layout.items.size();
}

// A stack weight belongs to its direction. Keep explicit width and height
// modes when changing parents, without turning Fill width into Fill height.
void changeStackAxis(Placement& slot, LayoutKind from, LayoutKind to) {
    if (from == to) return;
    if ((from == LayoutKind::Horizontal && slot.width == glw::SizePolicy::Expanding) ||
        (from == LayoutKind::Vertical && slot.height == glw::SizePolicy::Expanding))
        slot.stretch = automaticWeight;
}

void insertItem(FormLayout& layout, FormItem item, const DropLocation& to) {
    if (layout.kind == LayoutKind::Grid) {
        item.cell = to.cell;
        layout.items.push_back(std::move(item));
    } else {
        item.cell = {};
        item.placement.rowSpan = item.placement.columnSpan = 1;
        layout.items.insert(layout.items.begin() + to.index, std::move(item));
    }
}
}

namespace {
template<class Visit>
void visitActionReferences(const Form& form, Visit visit) {
    const auto menu = [&](auto&& self, const fg::Json& entries) -> void {
        for (const auto& entry : entries.items()) {
            if (const auto id = entry["action"].asString(); !id.empty()) visit(id);
            self(self, entry["items"]);
        }
    };
    form.forEachControl([&](const auto& item) {
        const auto& settings = item.control()->properties;
        for (const auto& id : settings["contextActions"].items()) visit(id.asString());
        if (item.control()->type == "MenuBar" || item.control()->type == "ToolBar") menu(menu, settings["menus"]);
    });
}
}

std::vector<FormAction> readActions(const fg::Json& entries) {
    if ((!entries.isNull() && !entries.isArray()) || entries.size() > Form::maxItems)
        throw std::runtime_error("Invalid action list.");
    std::vector<FormAction> definitions;
    std::set<std::string> ids;
    for (const auto& entry : entries.items()) {
        auto id = entry["id"].asString();
        if (!validId(id) || !ids.insert(id).second || !entry["settings"].isObject())
            throw std::runtime_error("Invalid or duplicate action ID.");
        definitions.push_back({std::move(id), entry["settings"]});
    }
    return definitions;
}

fg::Json writeActions(const std::vector<FormAction>& definitions) {
    auto entries = fg::Json::array();
    for (const auto& action : definitions) {
        auto entry = fg::Json::object();
        entry.set("id", action.id);
        entry.set("settings", action.settings);
        entries.push(std::move(entry));
    }
    return entries;
}

void Form::validateActions(const std::vector<FormAction>& definitions) const {
    visitActionReferences(*this, [&](const auto& id) {
        if (std::ranges::find(definitions, id, &FormAction::id) == definitions.end())
            throw std::runtime_error("Unknown action: " + id);
    });
}

void Form::remapActions(const std::map<std::string, std::string>& ids) {
    if (ids.empty()) return;
    const auto menu = [&](auto& self, fg::Json& rows) -> void {
        for (auto& row : rows.items()) {
            if (row.has("action") && !row["action"].asString().empty()) row.set("action", ids.at(row["action"].asString()));
            if (row.has("items")) self(self, row["items"]);
        }
    };
    forEachControl([&](const auto& item) {
        auto& settings = find(item.id)->control()->properties;
        if (settings.has("contextActions"))
            for (auto& id : settings["contextActions"].items()) id = ids.at(id.asString());
        if ((item.control()->type == "MenuBar" || item.control()->type == "ToolBar") && settings.has("menus"))
            menu(menu, settings["menus"]);
    });
}

Form Form::load(const std::string& path, const ControlCatalog& catalog) {
    std::ifstream input(fg::file::path(path), std::ios::binary);
    if (!input) throw std::runtime_error("Cannot open " + path);
    std::ostringstream bytes;
    bytes << input.rdbuf();
    return fromJson(fg::Json::parse(bytes.str()), catalog);
}

namespace {
// The 0.7 event and the current event share a single handler. Preserve
// its connections by exposing the two components of the new output.
void upgradePointPins(fg::Graph& graph, const Form* owner) {
    constexpr std::string_view clicked = ".Point Clicked";
    std::map<fg::NodeId, fg::Node*> events;
    std::map<fg::NodeId, fg::Node*> additions;
    for (auto& node : graph.nodes) {
        // Pre-release 0.8 forms used the 0.7 ID with the new Point pin.
        if (node.def == "m:FormLineChart.Add Point") {
            if (node.defaults.contains("Point") || node.props.contains("split.in.Point"))
                node.def = "m:FormLineChart.Append Point";
            else additions.emplace(node.id, &node);
        }
        if (!owner || !node.def.starts_with("event:") || !node.def.ends_with(clicked)) continue;
        const auto* item = owner->find(node.def.substr(6, node.def.size() - 6 - clicked.size()));
        if (!item || !item->control() || item->control()->type != "LineChart") continue;
        if (node.prop("sig") == "(Series: string, X: float, Y: float)")
            node.props["sig"] = "(Series: string, Point: Point2D)";
        events.emplace(node.id, &node);
    }
    for (auto& link : graph.connections) {
        if (link.toPin == "Point" && additions.contains(link.toNode))
            additions.at(link.toNode)->def = "m:FormLineChart.Append Point";
        if (link.fromPin != "X" && link.fromPin != "Y") continue;
        if (auto it = events.find(link.fromNode); it != events.end()) {
            it->second->props["split.out.Point"] = "1";
            link.fromPin = "Point." + link.fromPin;
        }
    }
}
}

fg::Script readFormLogic(const fg::Json& json, const Form* owner) {
    auto script = fg::Script::fromJson(json);
    // Preserve a user-defined struct that predates the built-in ChartItem type.
    if (script.findStruct("ChartItem")) script.renameStruct("ChartItem", script.uniqueStructName("ChartItem"));
    if (!script.findStruct("ChartPoint")) script.renameStruct("ChartPoint", "Point2D");
    for (const auto* type : {"PieSlice", "TreeMapTile"})
        if (!script.findStruct(type)) script.renameStruct(type, "ChartItem");

    // Upgrade the old controls and byte input without losing existing graph connections.
    for (auto& graph : script.graphs) {
        upgradePointPins(graph, owner);
        for (auto& node : graph.nodes) {
            if (node.def == "form.open" || node.def == "form.dialog.custom") {
                if (auto old = node.defaults.extract("Path"); !old.empty()) {
                    old.key() = "Form";
                    node.defaults.insert(std::move(old));
                }
                for (auto& link : graph.connections)
                    if (link.toNode == node.id && link.toPin == "Path") link.toPin = "Form";
            }
            constexpr std::string_view search = "m:FormSearchField.";
            if (node.def.starts_with(search)) node.def.replace(0, search.size(), "m:FormLineEdit.");
            if (node.def == "m:FormStackedWidget.Set Active Page") node.def = "m:FormTabView.Set Active Tab";
            if (node.def == "m:FormStackedWidget.Get Active Page") node.def = "m:FormTabView.Get Active Tab";
            if (node.def == "m:FormStackedWidget.Get Page Count") node.def = "m:FormTabView.Get Tab Count";
        }
    }
    return script;
}

Form Form::fromJson(const fg::Json& json, const ControlCatalog& catalog, Storage storage, FormFonts* projectFonts) {
    if (json["format"].asString() != "flowgraph-form" || !json["version"].isInt() || json["version"].asInt() != formVersion)
        throw std::runtime_error("Unrecognized form format or version.");

    Form form;
    FormFonts local;
    if (!projectFonts) local.read(json["fonts"]);
    FormReader reader{catalog, projectFonts ? *projectFonts : local};
    form.colors = readChoice(json["colors"], formColors);
    form.style = readChoice(json["style"], formStyles);
    if (json.has("fixedSize")) {
        const auto& size = json["fixedSize"];
        const auto dimension = [&](const char* key, float minimum, float maximum) {
            const auto& value = size[key];
            if (!value.isInt() || value.asInt() < minimum || value.asInt() > maximum)
                throw std::runtime_error(std::string("Invalid fixed window ") + key);
            return static_cast<float>(value.asInt());
        };
        form.fixedSize = glw::Size{dimension("width", minWindow.width, maxWindow.width),
                                   dimension("height", minWindow.height, maxWindow.height)};
    }
    form.root = reader.readLayout(json["layout"], 1);
    form.normalizeRadioGroups();
    if (storage == Storage::Project) {
        if (json.has("logic")) throw std::runtime_error("Project forms must use the application script.");
        form.logic.name = json["name"].asString();
    } else form.logic = readFormLogic(json["logic"], &form);
    form.actions = readActions(json["actions"]);
    if (storage == Storage::Standalone) form.validateActions(form.actions);
    const auto& timers = json["timers"];
    if ((!timers.isNull() && !timers.isArray()) || timers.size() > maxTimers)
        throw std::runtime_error("Invalid form timer list.");
    std::set<std::string> timerIds;
    for (const auto& item : timers.items()) {
        FormTimer timer{.id = item["id"].asString(), .name = item["name"].asString()};
        if (!validId(timer.id) || !timerIds.insert(timer.id).second)
            throw std::runtime_error("Invalid or duplicate form timer ID.");
        timer.intervalMs = item["intervalMs"].asFloat(timer.intervalMs);
        if ((!item["intervalMs"].isNull() && !item["intervalMs"].isNumber()) || !FormTimer::validInterval(timer.intervalMs))
            throw std::runtime_error("Timer interval must be between 0 and 86400000 milliseconds.");
        timer.repeat = item["repeat"].asBool(timer.repeat);
        timer.startOnOpen = item["startOnOpen"].asBool(timer.startOnOpen);
        form.timers.push_back(std::move(timer));
    }
    const auto& plugins = json["requires"];
    if (!plugins.isNull() && !plugins.isArray()) throw std::runtime_error("Invalid form plugin requirements.");
    for (const auto& plugin : plugins.items()) {
        if (!plugin.isString() || plugin.asString().empty()) throw std::runtime_error("Invalid form plugin name.");
        form.requiredPlugins.push_back(plugin.asString());
    }
    return form;
}

void Form::rebaseUserControls(const std::string& previous, const std::string& destination) {
    namespace fs = std::filesystem;
    const auto owner = fs::absolute(fg::file::path(destination)).lexically_normal();
    const auto base = previous.empty() ? owner.parent_path() : fs::absolute(fg::file::path(previous)).parent_path();
    visitControls(root, [&](FormItem& item) {
        if (item.control()->type != "UserControl") return;
        const auto source = item.control()->properties["source"].asString();
        if (source.empty() || source.starts_with("plugin:")) return;
        const auto path = (base / fg::file::path(source)).lexically_normal();
        std::error_code error;
        if (owner == path || fs::equivalent(owner, path, error))
            throw std::runtime_error("A form cannot contain itself.");
        const auto relative = path.lexically_relative(owner.parent_path());
        const auto link = (relative.empty() ? path : relative).generic_u8string();
        item.control()->properties.set("source", std::string(link.begin(), link.end()));
    });
}

void Form::save(const std::string& path) const {
    fg::file::replace(path, toJson().dump(2));
}

fg::Json Form::toJson(Storage storage, FormFonts* projectFonts) const {
    fg::Json json = fg::Json::object();
    json.set("format", "flowgraph-form");
    json.set("version", formVersion);
    writeChoice(json, "colors", colors, formColors);
    writeChoice(json, "style", style, formStyles);
    if (fixedSize) {
        auto size = fg::Json::object();
        size.set("width", static_cast<int>(fixedSize->width));
        size.set("height", static_cast<int>(fixedSize->height));
        json.set("fixedSize", std::move(size));
    }
    FormFonts local;
    json.set("layout", writeLayout(root, projectFonts ? *projectFonts : local));
    if (!projectFonts) local.write(json);
    if (storage == Storage::Project) json.set("name", logic.name);
    else json.set("logic", logic.toJson());
    if (!actions.empty()) json.set("actions", writeActions(actions));
    if (!timers.empty()) {
        auto entries = fg::Json::array();
        for (const auto& timer : timers) {
            auto item = fg::Json::object();
            item.set("id", timer.id);
            if (!timer.name.empty()) item.set("name", timer.name);
            item.set("intervalMs", timer.intervalMs);
            item.set("repeat", timer.repeat);
            item.set("startOnOpen", timer.startOnOpen);
            entries.push(std::move(item));
        }
        json.set("timers", std::move(entries));
    }
    if (!requiredPlugins.empty()) {
        auto plugins = fg::Json::array();
        for (const auto& plugin : requiredPlugins) plugins.push(plugin);
        json.set("requires", std::move(plugins));
    }
    return json;
}

bool FormTimer::validInterval(double milliseconds) {
    return milliseconds >= minIntervalMs && milliseconds <= maxIntervalMs;
}

const std::string& FormItem::displayTitle() const {
    if (!name.empty()) return name;
    if (layout() && title.find_first_not_of(" \t\n\r") == std::string::npos) return id;
    return title;
}

bool FormLayout::contains(Cell cell) const {
    return cell.row >= 0 && cell.column >= 0 && cell.row < rows && cell.column < columns;
}

const FormItem* FormLayout::itemAt(Cell cell) const {
    const auto it = std::ranges::find_if(items, [&](const FormItem& item) {
        return cell.row >= item.cell.row && cell.row < item.cell.row + item.placement.rowSpan &&
               cell.column >= item.cell.column && cell.column < item.cell.column + item.placement.columnSpan;
    });
    return it == items.end() ? nullptr : &*it;
}

bool FormLayout::canPlace(Cell cell, int rowCount, int columnCount, const FormItem* except) const {
    if (!contains(cell) || rowCount < 1 || columnCount < 1 || rowCount > rows - cell.row || columnCount > columns - cell.column)
        return false;
    return std::ranges::none_of(items, [&](const FormItem& item) {
        return &item != except && cell.row < item.cell.row + item.placement.rowSpan && item.cell.row < cell.row + rowCount &&
               cell.column < item.cell.column + item.placement.columnSpan && item.cell.column < cell.column + columnCount;
    });
}

void FormLayout::setKind(LayoutKind next) {
    if (kind == next || hasPages(kind) || hasPages(next)) return;
    if (kind == LayoutKind::Grid) {
        std::ranges::sort(items, {}, [](const FormItem& item) { return std::pair{item.cell.row, item.cell.column}; });
        for (auto& item : items) item.placement.rowSpan = item.placement.columnSpan = 1;
    } else if (next == LayoutKind::Grid) {
        const auto count = static_cast<int>(items.size());
        columns = std::max(columns, (count + Form::maxTracks - 1) / Form::maxTracks);
        rows = std::max(rows, (count + columns - 1) / columns);
        for (int i = 0; i < count; ++i) items[i].cell = {i / columns, i % columns};
    }
    for (auto& item : items) changeStackAxis(item.placement, kind, next);
    kind = next;
}

const FormItem* Form::find(const std::string& id) const { return locate(root, id).item(); }
FormItem* Form::find(const std::string& id) { return const_cast<FormItem*>(std::as_const(*this).find(id)); }

const FormLayout* Form::layout(const std::string& id) const {
    if (id.empty()) return &root;
    if (const auto* item = find(id)) return item->layout();
    return nullptr;
}
FormLayout* Form::layout(const std::string& id) { return const_cast<FormLayout*>(std::as_const(*this).layout(id)); }

const FormLayout* Form::parentLayout(const std::string& id) const { return locate(root, id).parent; }

std::optional<LayoutKind> Form::parentLayoutKind(const std::string& id) const {
    if (const auto* parent = parentLayout(id)) return parent->kind;
    return {};
}

void Form::forEachControl(const std::function<void(const FormItem&)>& visitor) const { visitControls(root, visitor); }
bool Form::usesAction(const std::string& id) const {
    bool used = false;
    visitActionReferences(*this, [&](const auto& ref) { used |= ref == id; });
    return used;
}

void Form::normalizeRadioGroups(const std::string& preferred) {
    std::map<std::string, Control*> named;
    const auto visit = [&](auto&& self, FormLayout& layout) -> void {
        Control* local = nullptr;
        for (auto& item : layout.items) {
            if (auto* nested = item.layout()) {
                self(self, *nested);
                continue;
            }
            auto& control = *item.control();
            const auto& properties = control.properties;
            if (control.type != "RadioButton" || !properties["checked"].asBool()) continue;
            const auto name = properties["group"].asString();
            auto& selected = name.empty() ? local : named[name];
            if (selected && item.id != preferred) control.properties.set("checked", false);
            else {
                if (selected) selected->properties.set("checked", false);
                selected = &control;
            }
        }
        for (auto& dock : layout.docks) self(self, *dock.layout());
    };
    visit(visit, root);
}

void Form::forEachItem(const std::function<void(const FormItem&)>& visitor) const { visitItems(root, visitor); }

const FormItem* Form::titleBarMenu() const {
    const FormItem* menu = nullptr;
    forEachControl([&](const FormItem& item) {
        if (!menu && item.control()->type == "MenuBar" && item.control()->properties["titleBar"].asBool())
            menu = &item;
    });
    return menu;
}

bool Form::canAdd(const DropLocation& to) const {
    const auto* target = layout(to.container);
    return target && validDestination(*target, to) && (target->kind != LayoutKind::Grid || !target->itemAt(to.cell)) &&
           (to.container.empty() || locate(root, to.container).depth < maxDepth) && extent(root).count < maxItems;
}

bool Form::canAddDock(const std::string& container) const {
    const auto* target = layout(container);
    return target && !hasPages(target->kind) && (container.empty() || locate(root, container).depth + 1 < maxDepth) &&
           extent(root).count < maxItems;
}

bool Form::canMove(const std::string& id, const DropLocation& to) const {
    const auto source = locate(root, id);
    const auto* target = layout(to.container);
    if (!source.parent || !target || (!source.dock && !validDestination(*target, to))) return false;
    if (hasPages(target->kind) &&
        (source.dock || !source.item()->layout() || hasPages(source.item()->layout()->kind) || (source.item()->layout()->panelExpanded || source.item()->layout()->groupBox))) return false;
    if (const auto* nested = source.item()->layout()) {
        if (id == to.container || locate(*nested, to.container).parent) return false;
        const int parentDepth = to.container.empty() ? 0 : locate(root, to.container).depth;
        if (parentDepth + extent(*nested).depth >= maxDepth) return false;
    }
    if (source.dock) {
        if (to.dockSide && std::ranges::find(dockSides, *to.dockSide, &FormChoice<glw::DockSide>::value) == dockSides.end())
            return false;
        return source.parent != target || (to.dockSide && *to.dockSide != source.item()->dock->side);
    }
    if (target->kind == LayoutKind::Grid) {
        const auto* occupied = target->itemAt(to.cell);
        const auto* item = source.item();
        if (occupied && occupied != item)
            return source.parent == target && item->placement.rowSpan == 1 && item->placement.columnSpan == 1 &&
                   occupied->placement.rowSpan == 1 && occupied->placement.columnSpan == 1;
        return (source.parent != target || item->cell != to.cell) &&
               target->canPlace(to.cell, item->placement.rowSpan, item->placement.columnSpan, item);
    }
    return source.parent != target || (to.index != source.index && to.index != source.index + 1);
}

bool Form::add(FormItem item, const DropLocation& to) {
    if (!validId(item.id) || find(item.id)) return false;
    if (item.dock) {
        const auto* content = item.layout();
        if (!canAddDock(to.container) || !content || hasPages(content->kind) || (content->panelExpanded || content->groupBox) ||
            !content->items.empty() || !content->docks.empty()) return false;
        if (to.dockSide) item.dock->side = *to.dockSide;
        if (std::ranges::find(dockSides, item.dock->side, &FormChoice<glw::DockSide>::value) == dockSides.end()) return false;
        layout(to.container)->docks.push_back(std::move(item));
        return true;
    }
    if (!canAdd(to)) return false;
    const auto& target = *layout(to.container);
    if (hasPages(target.kind) && (!item.layout() || hasPages(item.layout()->kind) || (item.layout()->panelExpanded || item.layout()->groupBox))) return false;
    if (target.kind == LayoutKind::Grid && !target.canPlace(to.cell, item.placement.rowSpan, item.placement.columnSpan)) return false;
    if (const auto* nested = item.layout(); nested && (!nested->items.empty() || !nested->docks.empty() ||
        (!to.container.empty() && locate(root, to.container).depth + 1 >= maxDepth))) return false;
    if (auto* control = item.control(); control && control->type == "MenuBar" &&
        std::as_const(control->properties)["titleBar"].isNull()) {
        control->properties.set("titleBar", titleBarMenu() == nullptr);
    }
    insertItem(*layout(to.container), std::move(item), to);
    return true;
}

bool Form::move(const std::string& id, const DropLocation& to) {
    if (!canMove(id, to)) return false;
    const auto source = locate(root, id);
    auto& from = *const_cast<FormLayout*>(source.parent);
    if (source.dock) {
        if (to.dockSide) from.docks[source.index].dock->side = *to.dockSide;
        if (source.parent == layout(to.container)) return true;
        auto item = std::move(from.docks[source.index]);
        from.docks.erase(from.docks.begin() + source.index);
        layout(to.container)->docks.push_back(std::move(item));
        return true;
    }
    auto& target = *layout(to.container);
    auto& current = from.items[source.index];
    if (&from == &target && target.kind == LayoutKind::Grid) {
        if (const auto* occupied = target.itemAt(to.cell); occupied && occupied != &current)
            const_cast<FormItem*>(occupied)->cell = current.cell;
        current.cell = to.cell;
        return true;
    }

    auto destination = to;
    if (&from == &target && source.index < destination.index) --destination.index;
    auto item = std::move(current);
    changeStackAxis(item.placement, from.kind, target.kind);
    from.items.erase(from.items.begin() + source.index);
    // Erasing an earlier sibling can relocate the destination layout.
    const auto radioId = item.control() && item.control()->type == "RadioButton" ? item.id : std::string{};
    insertItem(*layout(destination.container), std::move(item), destination);
    if (!radioId.empty()) normalizeRadioGroups(radioId);
    return true;
}

std::optional<RemovedItem> Form::remove(const std::string& id) {
    const auto location = locate(root, id);
    if (!location.parent) return {};
    RemovedItem removed{.parent = location.owner ? location.owner->id : std::string{}};
    if (const auto* nested = location.item()->layout()) {
        removed.layouts.push_back(id);
        visitItems(*nested, [&](const FormItem& child) {
            (child.layout() ? removed.layouts : removed.controls).push_back(child.id);
        });
    } else removed.controls.push_back(id);
    auto& parent = *layout(removed.parent);
    auto& items = location.dock ? parent.docks : parent.items;
    items.erase(items.begin() + location.index);
    return removed;
}
}
