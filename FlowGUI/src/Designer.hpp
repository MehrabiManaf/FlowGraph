// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Form.hpp"
namespace glw { class Action; }

namespace flowgui {
struct DesignerCallbacks {
    std::function<void(const Form&)> persist;
    std::function<void(const FormItem&)> itemAdded;
    std::function<bool(const std::string&)> isIdReserved;
    std::function<void(const std::string&, const std::string&)> editEvent;
    std::function<bool(const RemovedItem&)> hasBindings;
    std::function<void(Form, const RemovedItem&)> remove;
};

struct DesignerWorkspace {
    std::unique_ptr<glw::Widget> view;
    std::shared_ptr<glw::Action> rootLayout;
    std::shared_ptr<glw::Action> deleteItem;
};

DesignerWorkspace makeDesigner(glw::Application&, Form&, const ControlCatalog&, DesignerCallbacks);
}
