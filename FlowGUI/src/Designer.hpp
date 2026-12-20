// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Form.hpp"
namespace glw { class Action; class DockArea; }

namespace flowgui {
using ProjectEdit = std::function<void(FormProject&, std::string& active)>;
struct DesignerCallbacks {
    std::function<void(const Form&, const std::string&)> persist;
    std::function<void(const FormItem&)> itemAdded;
    std::function<bool(const std::string&)> isIdReserved;
    std::function<void(const std::string&, const std::string&)> editEvent;
    std::function<bool(const RemovedItem&)> hasBindings;
    std::function<void(Form, const RemovedItem&)> remove;
    std::vector<std::string> pluginComponents;
    const FormProject* project = nullptr;
    std::function<std::string()> activeForm;
    std::function<void(const std::string&)> activateForm;
    std::function<void(ProjectEdit)> editProject;
    std::function<void(const std::string&, const char*, fg::Json)> editAction;
    std::function<void(const std::string&, const std::string&)> exportForm;
};

struct DesignerWorkspace {
    std::unique_ptr<glw::DockArea> view;
    std::shared_ptr<glw::Action> rootLayout;
    std::shared_ptr<glw::Action> deleteItem;
    std::shared_ptr<glw::Action> importForm;
    std::function<void()> restored;
};

bool hasLocalActions(const FormItem& item);
DesignerWorkspace makeDesigner(glw::Application&, Form&, const ControlCatalog&, DesignerCallbacks);
}
