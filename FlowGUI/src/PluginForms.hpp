// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Form.hpp"

namespace flowgui {
// Only the GUI host loads the optional companion module of a registered plugin.
void loadPluginUi(fg::Runtime&, std::vector<std::string>& errors);

// Keys are portable plugin:Provider/Control.flowui references, never script-supplied paths.
class PluginForms {
public:
    PluginForms() = default;
    explicit PluginForms(const fg::Runtime&);
    const auto& files() const { return files_; }
    const std::string& filename(const std::string& key) const;
    const FormProject& preview(const std::string& key) const;
private:
    std::map<std::string, std::string> files_;
    mutable std::map<std::string, FormProject> previews_;
};
}
