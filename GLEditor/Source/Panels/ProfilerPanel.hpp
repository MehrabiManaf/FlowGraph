// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <FlowGraphEditorCore/RunSession.hpp>
#include <GLWidgets/Charts/FlameGraph.hpp>
#include <GLWidgets/Widgets/Button.hpp>
#include <GLWidgets/Widgets/ComboBox.hpp>

namespace fged::gl {
class ProfilerPanel final : public glw::Widget {
public:
    ProfilerPanel(core::RunSession& run, std::function<void(std::string, fg::NodeId)> locate);
    void sync();
protected:
    void onVisibleChanged(bool) override { sync(); }
    void onRootChanged() override { sync(); }
private:
    void refresh();
    void draw(bool reset);
    core::RunSession& run_;
    glw::Timer timer_;
    glw::FlameGraph* chart_ = nullptr;
    glw::Label* summary_ = nullptr;
    glw::Button* freeze_ = nullptr;
    glw::ComboBox* hotspots_ = nullptr;
    std::shared_ptr<fg::ScriptProfile> capture_;
    fg::ScriptProfile::Snapshot snapshot_;
    std::vector<double> displayed_;
    std::vector<size_t> ranked_;
    bool waits_ = false, frozen_ = false;
};
} // namespace fged::gl
