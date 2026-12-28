// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Form.hpp"
#include <FlowGraphExtensions/Project.hpp>

namespace flowgui {
// Only the GUI host loads the optional companion module of a registered plugin.
void loadPluginUi(fg::Runtime&, std::vector<std::string>& errors, const fg::extensions::Packages&);
std::vector<std::string> configureRuntime(fg::Runtime&, const std::string& path, const std::string& plugins,
                                          const fg::extensions::Packages&);

// Keys are portable plugin:Provider/Control.flowui references, never script-supplied paths.
class PluginForms {
public:
    PluginForms() = default;
    explicit PluginForms(const fg::Runtime&, const fg::extensions::Packages& packages = {});
    const auto& files() const { return files_; }
    std::set<std::string> providers(const FormProject& project) const;
    const std::string& filename(const std::string& key) const;
    FormProject load(const std::string& key) const;
    const FormProject& preview(const std::string& key) const;
private:
    std::map<std::string, std::string> files_;
    std::map<std::string, fg::ExtensionRequirement> owners_;
    mutable std::map<std::string, FormProject> previews_;
};
}
