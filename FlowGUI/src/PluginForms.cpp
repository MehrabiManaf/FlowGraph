// SPDX-License-Identifier: GPL-3.0-only
#include "PluginForms.hpp"
#include "FileIo.hpp"
#include <algorithm>
#include <filesystem>

namespace flowgui {
namespace fs = std::filesystem;

void loadPluginUi(fg::Runtime& runtime, std::vector<std::string>& errors) {
    // Loading a companion appends to both plugin vectors. Visit only the original providers.
    const auto count = runtime.loadedPlugins().size();
    for (std::size_t i = 0; i < count; ++i) {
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

PluginForms::PluginForms(const fg::Runtime& runtime) {
    for (std::size_t i = 0; i < runtime.loadedPlugins().size(); ++i) {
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

const std::string& PluginForms::filename(const std::string& key) const {
    const auto it = files_.find(key);
    if (it == files_.end()) throw std::runtime_error("Missing plugin control: " + key);
    return it->second;
}

const FormProject& PluginForms::preview(const std::string& key) const {
    if (const auto it = previews_.find(key); it != previews_.end()) return it->second;
    return previews_.emplace(key, FormProject::load(filename(key), standardControls())).first->second;
}
}
