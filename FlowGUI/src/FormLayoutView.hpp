// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Form.hpp"
#include <GLWidgets/Widgets/TabView.hpp>

namespace flowgui {
using ItemView = std::function<std::unique_ptr<glw::Widget>(const FormItem&)>;
void buildLayout(glw::Widget& owner, const FormLayout& layout, const ItemView& create);
std::unique_ptr<glw::ScrollArea> makeScrollArea(ScrollSettings settings, std::unique_ptr<glw::Widget> content);
std::unique_ptr<glw::Widget> frameNestedDockArea(std::unique_ptr<glw::Widget> area);

class FormTabView : public glw::TabView {
public:
    FormTabView(const FormLayout& layout, const ItemView& create);
    std::string activeKey() const;
    void selectKey(std::string_view key);
    void setOnUserTabChanged(std::function<void(std::string)> changed);
    const std::string& keyAt(std::size_t index) const { return keys_[index]; }
private:
    std::vector<std::string> keys_;
    bool selecting_ = false;
};

class FormDockArea final : public glw::DockArea {
public:
    FormDockArea();
    ~FormDockArea() override;
    void addDock(const FormItem& item, std::unique_ptr<glw::Widget> content);
    void setDockVisible(const std::string& id, bool visible);
    void setDockTitle(const std::string& id, glw::LocalizedText title);
    void activateDock(const std::string& id);

private:
    std::map<std::string, DockPlacement> placements_;
    std::map<std::string, glw::DockPanel> closed_;
};

class FormDockContent final : public glw::Widget {
public:
    FormDockContent(FormDockArea& area, std::string id) : area_(area), id_(std::move(id)) {}
    void setPanelVisible(bool visible) { area_.setDockVisible(id_, visible); }
    void setPanelTitle(glw::LocalizedText title) { area_.setDockTitle(id_, std::move(title)); }
    void activate() { area_.activateDock(id_); }
private:
    FormDockArea& area_;
    std::string id_;
};
}
