// SPDX-License-Identifier: GPL-3.0-only
#include "PluginForms.hpp"
#include "FileIo.hpp"
#include <algorithm>
#include <filesystem>

namespace flowgui {
namespace fs = std::filesystem;

static bool managed(const fg::extensions::Packages& packages, const std::string& module) {
    return std::ranges::any_of(packages, [&](const auto& package) { return package.provides(module); });
}

void loadPluginUi(fg::Runtime& runtime, std::vector<std::string>& errors, const fg::extensions::Packages& packages) {
    // Loading a companion appends to both plugin vectors. Visit only the original providers.
    const auto count = runtime.loadedPlugins().size();
    for (std::size_t i = 0; i < count; ++i) {
        if (managed(packages, runtime.loadedPlugins()[i])) continue;
        auto file = fg::file::path(runtime.loadedPluginFiles()[i]);
        if (file.parent_path().extension() == ".controls") continue;
        const auto name = runtime.loadedPlugins()[i] + "UI";
        auto module = fg::file::path(name);
        module += file.extension();
        const auto path = file.replace_extension(".controls") / module;
        std::error_code ec;
        if (!fs::exists(path, ec)) {
            if (ec) errors.push_back(fg::file::utf8(path) + ": " + ec.message());
            continue;
        }
        if (std::ranges::find(runtime.loadedPlugins(), name) != runtime.loadedPlugins().end()) {
            errors.push_back("Duplicate FlowGUI plugin: " + name);
            continue;
        }
        std::string error;
        if (!runtime.loadPlugin(fg::file::utf8(path), &error)) errors.push_back(std::move(error));
    }
}

PluginForms::PluginForms(const fg::Runtime& runtime, const fg::extensions::Packages& packages) {
    for (const auto& package : packages) {
        for (const auto& control : package.manifest.controls) {
            const auto key = "plugin:" + package.manifest.id + "/" + control.substr(std::string_view("controls/").size());
            files_.emplace(key, fg::file::utf8(package.directory / control));
            owners_.emplace(key, fg::ExtensionRequirement{package.manifest.id, package.manifest.version.str(), {}, false});
        }
    }
    for (std::size_t i = 0; i < runtime.loadedPlugins().size(); ++i) {
        if (managed(packages, runtime.loadedPlugins()[i])) continue;
        auto file = fg::file::path(runtime.loadedPluginFiles()[i]);
        if (file.parent_path().extension() == ".controls") continue;
        const auto folder = file.replace_extension(".controls");
        std::error_code ec;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            const auto& path = it->path();
            if (path.extension() != ".flowui" || !it->is_regular_file(ec)) continue;
            const auto key = "plugin:" + runtime.loadedPlugins()[i] + "/" + fg::file::utf8(path.filename());
            files_.emplace(key, fg::file::utf8(path));
        }
    }
}

std::set<std::string> PluginForms::providers(const FormProject& project) const {
    std::set<std::string> ids;
    if (owners_.empty()) return ids;
    for (const auto& [id, page] : project.forms) {
        page.forEachControl([&](const FormItem& item) {
            if (item.control()->type != "UserControl") return;
            const auto owner = owners_.find(item.control()->properties["source"].asString());
            if (owner != owners_.end()) ids.insert(owner->second.id);
        });
    }
    return ids;
}

const std::string& PluginForms::filename(const std::string& key) const {
    const auto it = files_.find(key);
    if (it == files_.end()) throw std::runtime_error("Missing plugin control: " + key);
    return it->second;
}

FormProject PluginForms::load(const std::string& key) const {
    auto project = FormProject::load(filename(key), standardControls());
    // A packaged control has its own runtime. Use the same provider version as its host.
    if (const auto it = owners_.find(key); it != owners_.end())
        project.logic.extensions = fg::extensions::mergeRequirements(project.logic.extensions, {it->second});
    return project;
}

const FormProject& PluginForms::preview(const std::string& key) const {
    if (const auto it = previews_.find(key); it != previews_.end()) return it->second;
    return previews_.emplace(key, load(key)).first->second;
}
}
