// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Form.hpp"
#include <GLWidgets/Widgets/TabView.hpp>
#include <GLWidgets/Widgets/ToolBar.hpp>
#include <GLWidgets/Widgets/Splitter.hpp>

namespace flowgui {
using ItemView = std::function<std::unique_ptr<glw::Widget>(const FormItem&)>;
std::optional<glw::DockSide> toolbarSide(const FormItem& item);
bool hasDockPanels(const FormLayout& layout);
class FormToolBar : public glw::ToolBar {
public:
    std::function<void(bool)> setPanelVisible;
};
void buildLayout(glw::Widget& owner, const FormLayout& layout, const ItemView& create);
std::unique_ptr<glw::ScrollArea> makeScrollArea(ScrollSettings settings, std::unique_ptr<glw::Widget> content);
std::unique_ptr<glw::Widget> frameNestedDockArea(std::unique_ptr<glw::Widget> area);

class FormSplitter final : public glw::Splitter {
public:
    FormSplitter(const FormLayout&, const ItemView&);
    void setOnResized(std::function<void()> callback) { resized_ = std::move(callback); }
    void equalize();
    std::vector<float> weights() const;
private:
    void onMouse(glw::MouseEvent&) override;
    std::function<void()> resized_;
    std::vector<float> before_;
};

class FormGroupBox final : public glw::Widget {
public:
    FormGroupBox(const std::string& title, std::unique_ptr<glw::Widget> body, bool showTitle);
    void setTitle(std::string title);
private:
    void paint(glw::PaintContext&) override;
};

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

class FormDockContent : public glw::Widget {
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
