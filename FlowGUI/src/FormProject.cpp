// SPDX-License-Identifier: GPL-3.0-only
#include "Form.hpp"
#include "FormFonts.hpp"
#include "ControlFont.hpp"
#include "FileIo.hpp"
#include <FlowGraphExtensions/Project.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <utility>

namespace flowgui {
std::string formKey(const std::string& id, const std::string& key) {
    // The original standalone form keeps its bindings, independently of later startup changes.
    if (id.empty() || id == "F1") return key;
    if (key.starts_with("Action.")) return key;
    if (key.starts_with("Timer.")) {
        const auto pos = key.find('.') + 1;
        return key.substr(0, pos) + id + "/" + key.substr(pos);
    }
    return id + "/" + key;
}

namespace {
namespace fs = std::filesystem;

fg::Json readDocument(const std::string& path) {
    std::ifstream input(fg::file::path(path), std::ios::binary);
    if (!input) throw std::runtime_error("Cannot open " + path);
    std::ostringstream bytes;
    bytes << input.rdbuf();
    return fg::Json::parse(bytes.str());
}

bool referencesForm(const fg::Node& node) {
    return itemFormNode(node.def) || node.def == "form.open" || node.def == "form.dialog.custom" || node.def == "std.exit";
}

// Inline references participate in layout recursion. Windows and dialogs are created on demand.
template<class Visit>
void references(const Form& form, Visit visit) {
    form.forEachControl([&](const FormItem& item) {
        if (item.control()->type == "UserControl") visit(item.control()->properties["source"].asString(), true);
    });
    for (const auto& graph : form.logic.graphs)
        for (const auto& node : graph.nodes)
            if (referencesForm(node) && node.defaults.contains("Form")) {
                const auto value = node.defaults.at("Form").str();
                if (!value.empty()) visit(value, false);
            }
}

template<class Translate>
void remap(Form& form, Translate translate) {
    form.forEachControl([&](const FormItem& item) {
        if (item.control()->type != "UserControl") return;
        const auto source = item.control()->properties["source"].asString();
        if (!source.starts_with("plugin:"))
            form.find(item.id)->control()->properties.set("source", translate(source));
    });
    for (auto& graph : form.logic.graphs)
        for (auto& node : graph.nodes)
            if (referencesForm(node) && node.defaults.contains("Form")) {
                auto& value = node.defaults.at("Form");
                if (!value.str().empty()) value = fg::Value(translate(value.str()));
            }
}

using Bindings = std::map<std::string, std::string>;
void mapKeys(Bindings& keys, const Form& form, const std::string& from, const std::string& to) {
    const auto add = [&](const std::string& name) { keys[formKey(from, name)] = formKey(to, name); };
    add("Form");
    form.forEachItem([&](const FormItem& item) { add(item.id); });
    for (const auto& timer : form.timers) add(timer.key());
}

std::string binding(const fg::Node& node) {
    if (node.def.starts_with("hostvar:")) return node.def.substr(8);
    if (!node.def.starts_with("event:") && !node.def.starts_with("fn:")) return {};
    auto name = node.def.substr(node.def.find(':') + 1);
    return name.substr(0, name.find('.', name.starts_with("Timer.") || name.starts_with("Action.") ? name.find('.') + 1 : 0));
}

// Older projects qualified each action by the owning form. Import definitions once
// and move every reference (including event nodes) to its stable application key.
Bindings importActions(std::vector<FormAction>& target, std::vector<FormAction> source, Bindings& keys,
                       const std::string& owner = {}) {
    Bindings ids;
    for (auto& action : source) {
        const auto old = action.id;
        const auto prefix = owner.empty() || owner == "F1" ? "" : owner + "/";
        for (int suffix = 2; std::ranges::find(target, action.id, &FormAction::id) != target.end(); ++suffix)
            action.id = old + "_" + std::to_string(suffix);
        ids.emplace(old, action.id);
        keys.emplace("Action." + prefix + old, action.key());
        target.push_back(std::move(action));
    }
    return ids;
}

void rebind(fg::Script& script, const Bindings& keys) {
    for (auto& graph : script.graphs) {
        for (auto& node : graph.nodes) {
            const auto key = binding(node);
            if (auto it = keys.find(key); it != keys.end()) {
                if (node.def.starts_with("fn:") && key == "Form") continue; // e.g. Form.Asset Path
                node.def.replace(node.def.find(':') + 1, key.size(), it->second);
            }
        }
    }
}

void merge(fg::Script& app, fg::Script added, const Bindings& keys) {
    app.extensions = fg::extensions::mergeRequirements(app.extensions, added.extensions);
    const auto unique = [](const std::string& name, auto taken) {
        for (int n = 2;; ++n) {
            auto next = name + "_" + std::to_string(n);
            if (!taken(next)) return next;
        }
    };
    for (auto& type : added.structs) {
        const auto old = type.name;
        if (app.findStruct(old)) added.renameStruct(old, unique(old, [&](const auto& name) { return app.findStruct(name) || added.findStruct(name); }));
    }
    for (auto& variable : added.variables) {
        const auto old = variable.name;
        if (app.findVariable(old)) added.renameVariable(old, unique(old, [&](const auto& name) { return app.findVariable(name) || added.findVariable(name); }));
    }
    for (auto& graph : added.graphs) {
        const auto old = graph.name;
        if (app.findGraph(old)) {
            auto next = unique(old, [&](const auto& name) { return app.findGraph(name) || added.findGraph(name); });
            if (graph.kind == fg::GraphKind::Function) added.renameFunction(old, next);
            else graph.name = next;
        }
    }
    rebind(added, keys);
    for (auto& v : added.variables) app.variables.push_back(std::move(v));
    for (auto& type : added.structs) app.structs.push_back(std::move(type));
    for (auto& graph : added.graphs) app.graphs.push_back(std::move(graph));
}

template<class Visit>
void linkedForms(const fg::Script& script, Visit visit) {
    for (const auto& graph : script.graphs)
        for (const auto& node : graph.nodes)
            if (referencesForm(node) && node.defaults.contains("Form")) {
                const auto key = node.defaults.at("Form").str();
                if (!key.empty()) visit(key);
            }
}
}

void FormProject::absorb(const std::string& id) {
    auto& form = forms.at(id);
    Bindings keys;
    mapKeys(keys, form, {}, id);
    form.remapActions(importActions(actions, std::exchange(form.actions, {}), keys));
    auto script = std::exchange(form.logic, fg::Script{});
    form.logic.name = script.name;
    if (forms.size() == 1 || id == startup) {
        logic.name = script.name;
        logic.doc = std::move(script.doc);
    }
    merge(logic, std::move(script), keys);
}

FormProject FormProject::blank() {
    FormProject project;
    auto main = Form::blank();
    main.logic.name = "MainWindow";
    project.startup = project.add(std::move(main));
    return project;
}

std::string FormProject::uniqueName(std::string name) const {
    if (name.find_first_not_of(" \t\r\n") == std::string::npos) name = "Form";
    std::string result = name;
    for (int suffix = 2; std::ranges::any_of(forms, [&](const auto& pair) { return pair.second.logic.name == result; }); ++suffix)
        result = name + std::to_string(suffix);
    return result;
}

std::string FormProject::insert(Form form) {
    form.logic.name = uniqueName(form.logic.name);
    std::string id;
    do {
        if (nextId_ >= INT64_MAX) throw std::runtime_error("No form IDs available.");
        id = "F" + std::to_string(nextId_++);
    } while (forms.contains(id));
    forms.emplace(id, std::move(form));
    return id;
}

std::string FormProject::add(Form form) {
    const auto id = insert(std::move(form));
    absorb(id);
    return id;
}

const Form& FormProject::resolve(const std::string& source) const {
    if (!source.starts_with("form:")) throw std::runtime_error("Choose a form in this project.");
    auto found = forms.find(source.substr(5));
    if (found == forms.end()) throw std::runtime_error("Missing form: " + source);
    return found->second;
}

void FormProject::validate() const {
    if (actions.size() > Form::maxItems) throw std::runtime_error("Too many actions.");
    std::set<std::string> actionIds;
    std::set<std::pair<glw::platform::Key, glw::platform::KeyModifiers>> shortcuts;
    for (const auto& action : actions) {
        if (action.id.empty() || !actionIds.insert(action.id).second) throw std::runtime_error("Invalid or duplicate action ID.");
        const auto shortcut = glw::Shortcut::parse(action.settings["shortcut"].asString());
        if (!shortcut || (!shortcut->empty() && !shortcuts.emplace(shortcut->key, shortcut->modifiers).second))
            throw std::runtime_error("Invalid or duplicate shortcut for " + action.displayName());
    }
    if (!forms.contains(startup)) throw std::runtime_error("Choose a startup form.");
    linkedForms(logic, [&](const auto& key) { resolve(key); });
    std::set<std::string> names, visiting;
    std::map<std::string, int> heights;
    const auto walk = [&](auto& self, const std::string& id, int depth) -> int {
        if (depth > Form::maxDepth) throw std::runtime_error("Forms are nested too deeply.");
        if (auto it = heights.find(id); it != heights.end()) return it->second;
        if (!visiting.insert(id).second) throw std::runtime_error("Recursive form reference: " + forms.at(id).logic.name);
        int height = 1;
        references(forms.at(id), [&](const std::string& source, bool embedded) {
            if (embedded && source.starts_with("plugin:")) return;
            resolve(source);
            if (embedded) height = std::max(height, 1 + self(self, source.substr(5), depth + 1));
        });
        visiting.erase(id);
        heights.emplace(id, height);
        return height;
    };
    for (const auto& [id, form] : forms) {
        if (id.empty() || id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != id.npos)
            throw std::runtime_error("Invalid form ID.");
        if (form.logic.name.find_first_not_of(" \t\r\n") == id.npos || !names.insert(form.logic.name).second)
            throw std::runtime_error("Each form needs a unique name.");
        if (!form.actions.empty()) throw std::runtime_error("Project actions must be defined at application level.");
        form.forEachControl([&](const FormItem& item) {
            const auto& name = item.control()->textStyle;
            if (!name.empty() && !textStyles.contains(name)) throw std::runtime_error("Missing text style: " + name);
        });
        form.validateActions(actions);
        if (!form.logic.graphs.empty() || !form.logic.variables.empty() || !form.logic.structs.empty() ||
            !form.logic.extensions.empty())
            throw std::runtime_error("Project forms must use the application script.");
        if (walk(walk, id, 1) > Form::maxDepth) throw std::runtime_error("Forms are nested too deeply.");
    }
}

bool FormProject::canEmbed(const std::string& parent, const std::string& child) const {
    std::set<std::string> seen;
    const auto reaches = [&](auto& self, const std::string& id) -> bool {
        if (id == parent) return true;
        if (!seen.insert(id).second) return false;
        bool found = false;
        references(forms.at(id), [&](const std::string& source, bool embedded) {
            if (embedded && source.starts_with("form:") && !found) found = self(self, source.substr(5));
        });
        return found;
    };
    return forms.contains(parent) && forms.contains(child) && !reaches(reaches, child);
}

void FormProject::erase(const std::string& id) {
    if (id == startup) throw std::runtime_error("Choose another startup form first.");
    for (const auto& [key, form] : forms) {
        if (key == id) continue;
        references(form, [&](const std::string& source, bool) {
            if (source == "form:" + id) throw std::runtime_error("This form is used by " + form.logic.name + ".");
        });
    }
    Bindings keys;
    mapKeys(keys, forms.at(id), id, id);
    linkedForms(logic, [&](const auto& key) {
        if (key == "form:" + id) throw std::runtime_error("This form is used in Logic.");
    });
    for (const auto& graph : logic.graphs)
        for (const auto& node : graph.nodes)
            if (keys.contains(binding(node)) && !node.def.starts_with("fn:Form."))
                throw std::runtime_error("This form is used by " + graph.name + ".");
    forms.erase(id);
}

// A font is one override, so an explicit regular face can override a bold style.
void Control::inheritStyle(std::string name) {
    textStyle = std::move(name);
    fontData.reset();
    std::erase_if(properties.members(), [&](const auto& field) {
        return isFontProperty(field.first) || field.first == (type == "Label" ? "color" : "textColor");
    });
}

Control Control::styleSnapshot() const {
    Control style;
    style.fontData = fontData;
    storeControlFont(style.properties, controlFont(properties));
    const auto& ink = properties[type == "Label" ? "color" : "textColor"];
    if (ink.isString()) style.properties.set("textColor", ink);
    return style;
}

FormItem FormProject::styled(const FormItem& source) const {
    auto item = source;
    auto* control = item.control();
    if (!control) return item;
    auto it = textStyles.find(control->textStyle);
    if (it == textStyles.end()) return item;
    const auto& style = it->second;
    if (!std::ranges::any_of(control->properties.members(), [](const auto& field) { return isFontProperty(field.first); })) {
        storeControlFont(control->properties, controlFont(style.properties));
        control->fontData = style.fontData;
    }
    const auto ink = control->type == "Label" ? "color" : "textColor";
    if (!control->properties.has(ink) && style.properties.has("textColor"))
        control->properties.set(ink, style.properties["textColor"]);
    return item;
}

FormProject FormProject::subset(const std::string& id) const {
    FormProject result;
    result.nextId_ = nextId_;
    result.startup = id;
    result.logic = logic;
    result.actions = actions;
    result.textStyles = textStyles;
    std::vector<std::string> pending{id};
    // Include the definitions referenced by the application script, even when they are not inline.
    linkedForms(logic, [&](const auto& key) { pending.push_back(key.substr(5)); });
    Bindings owners;
    for (const auto& [key, form] : forms) {
        Bindings keys;
        mapKeys(keys, form, key, key);
        for (const auto& pair : keys) owners.emplace(pair.first, key);
    }
    for (const auto& graph : logic.graphs)
        for (const auto& node : graph.nodes)
            if (auto it = owners.find(binding(node)); it != owners.end()) pending.push_back(it->second);
    while (!pending.empty()) {
        auto key = pending.back();
        pending.pop_back();
        if (!result.forms.emplace(key, forms.at(key)).second) continue;
        references(forms.at(key), [&](const std::string& source, bool) {
            if (source.starts_with("form:")) pending.push_back(source.substr(5));
        });
    }
    return result;
}

std::string FormProject::import(FormProject other) {
    other.validate();
    // Check version conflicts before moving any forms or rebinding actions.
    const auto requirements = fg::extensions::mergeRequirements(logic.extensions, other.logic.extensions);
    other.logic.extensions.clear();
    std::map<std::string, std::string> names;
    for (auto& [name, style] : other.textStyles) {
        auto key = name;
        for (int i = 2; textStyles.contains(key); ++i) key = name + " " + std::to_string(i);
        names.emplace(name, key);
        textStyles.emplace(key, std::move(style));
    }
    for (auto& [id, form] : other.forms)
        form.forEachControl([&](const FormItem& item) {
            const auto& key = item.control()->textStyle;
            if (names.contains(key)) form.find(item.id)->control()->textStyle = names.at(key);
        });
    std::map<std::string, std::string> ids;
    for (auto& [key, form] : other.forms) ids.emplace(key, add(std::move(form)));
    Bindings keys;
    const auto actionIds = importActions(actions, std::move(other.actions), keys);
    for (const auto& [key, id] : ids) {
        forms.at(id).remapActions(actionIds);
        mapKeys(keys, forms.at(id), key, id);
        remap(forms.at(id), [&](const std::string& source) { return "form:" + ids.at(source.substr(5)); });
    }
    for (auto& graph : other.logic.graphs)
        for (auto& node : graph.nodes) {
            if ((node.def == "fn:UI.Get Text Style" || node.def == "m:FormControl.Set Text Style") &&
                node.defaults.contains("Name")) {
                auto& name = node.defaults.at("Name");
                if (name.kind() == fg::Value::Kind::String && names.contains(name.str()))
                    name = fg::Value(names.at(name.str()));
            }
            if (referencesForm(node) && node.defaults.contains("Form")) {
                auto& value = node.defaults.at("Form");
                if (!value.str().empty()) value = fg::Value("form:" + ids.at(value.str().substr(5)));
            }
        }
    merge(logic, std::move(other.logic), keys);
    logic.extensions = requirements;
    return ids.at(other.startup);
}

FormProject FormProject::load(const std::string& path, const ControlCatalog& catalog) {
    FormProject project;
    auto json = readDocument(path);
    if (json["format"].asString() == "flowgraph-project") {
        const auto version = json["version"].asInt();
        if ((version != 1 && version != 2 && version != 3) || !json["forms"].isArray())
            throw std::runtime_error("Unrecognized FlowGUI project version.");
        project.startup = json["startup"].asString();
        project.nextId_ = std::max<std::int64_t>(1, json["nextId"].asInt(1));
        Bindings actionKeys;
        if (version == 3) project.actions = readActions(json["actions"]);
        if (version >= 2) project.logic = readFormLogic(json["logic"]);
        const auto storage = version >= 2 ? Form::Storage::Project : Form::Storage::Standalone;
        FormFonts fonts;
        fonts.read(json["fonts"]);
        for (const auto& [key, data] : json["textStyles"].members()) {
            if (key.empty() || !data["properties"].isObject()) throw std::runtime_error("Invalid text style.");
            auto& style = project.textStyles[key];
            style.properties = data["properties"];
            if (data.has("fontResource"))
                style.fontData = fonts.resolve(data["fontResource"], static_cast<int>(controlFont(style.properties).face));
        }
        for (const auto& entry : json["forms"].items()) {
            const auto id = entry["id"].asString();
            if (!project.forms.emplace(id, Form::fromJson(entry, catalog, storage, &fonts)).second)
                throw std::runtime_error("Duplicate form ID.");
            if (version == 1) project.absorb(id);
            if (version == 2) {
                auto& form = project.forms.at(id);
                form.validateActions(form.actions);
                form.remapActions(importActions(project.actions, std::exchange(form.actions, {}), actionKeys, id));
            }
        }
        if (!actionKeys.empty()) rebind(project.logic, actionKeys);
    } else {
        // Import legacy files once. Shared children become a single definition, with separate instances at runtime.
        std::map<fs::path, std::string> loaded;
        const auto bring = [&](auto& self, fs::path file, int depth) -> std::string {
            file = fs::weakly_canonical(file);
            if (loaded.contains(file)) return loaded.at(file);
            if (depth > Form::maxDepth) throw std::runtime_error("Forms are nested too deeply.");
            auto form = depth ? Form::load(fg::file::utf8(file), catalog) : Form::fromJson(json, catalog);
            const auto id = project.insert(std::move(form));
            if (!depth) project.startup = id;
            loaded.emplace(file, id);
            remap(project.forms.at(id), [&](const std::string& source) {
                const auto target = file.parent_path() / fg::file::path(source);
                if (target.extension() != ".flowui") throw std::runtime_error("Expected a .flowui form: " + source);
                return "form:" + self(self, target, depth + 1);
            });
            project.absorb(id);
            return id;
        };
        bring(bring, fg::file::path(path), 0);
    }
    project.validate();
    return project;
}

void FormProject::save(const std::string& path) const {
    validate();
    auto json = fg::Json::object();
    json.set("format", "flowgraph-project");
    json.set("version", actions.empty() ? 2 : 3);
    if (!actions.empty()) json.set("actions", writeActions(actions));
    json.set("logic", logic.toJson());
    json.set("startup", startup);
    json.set("nextId", nextId_);
    FormFonts fonts;
    auto entries = fg::Json::array();
    for (const auto& [id, form] : forms) {
        auto entry = form.toJson(Form::Storage::Project, &fonts);
        entry.set("id", id);
        entries.push(std::move(entry));
    }
    json.set("forms", std::move(entries));
    if (!textStyles.empty()) {
        auto entriesByName = fg::Json::object();
        for (const auto& [key, style] : textStyles) {
            auto entry = fg::Json::object();
            entry.set("properties", style.properties);
            if (style.fontData) entry.set("fontResource", fonts.include(style.fontData));
            entriesByName.set(key, std::move(entry));
        }
        json.set("textStyles", std::move(entriesByName));
    }
    fonts.write(json);
    fg::file::replace(path, json.dump(2));
}
} // namespace flowgui
