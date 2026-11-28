// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: GPL-3.0-only
#include "ProfilerPanel.hpp"
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/CheckBox.hpp>
#include <GLWidgets/Widgets/LineEdit.hpp>
#include <GLWidgets/Widgets/ScrollArea.hpp>
#include <algorithm>
#include <iomanip>
#include <sstream>

namespace fged::gl {
using glw::tr;
namespace {
std::string number(double value) {
    std::ostringstream s;
    s << std::fixed << std::setprecision(value < 1 ? 3 : 1) << value;
    return s.str();
}
}

ProfilerPanel::ProfilerPanel(core::RunSession& run, std::function<void(std::string, fg::NodeId)> locate)
    : run_(run) {
    setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical, 4.0f));
    auto bar = std::make_unique<glw::Widget>();
    bar->setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Horizontal, 6.0f));
    bar->add(std::make_unique<glw::ComboBox>(glw::ComboBox::Props{
        .items = {tr("Execution"), tr("Waits")}, .onChanged = [this](size_t view) {
            waits_ = view == 1;
            draw(true);
        }}));
    bar->add(std::make_unique<glw::Button>(tr("New interval"), [this] {
        run_.enableProfiling(true);
        sync();
    }));
    hotspots_ = &bar->add(std::make_unique<glw::ComboBox>(glw::ComboBox::Props{
        .items = {tr("Hotspots")}, .onChanged = [this, locate = std::move(locate)](size_t index) {
            if (capture_ == run_.profile() && index && index <= ranked_.size()) {
                const auto& row = snapshot_.rows[ranked_[index - 1]];
                locate(row.graph, row.node);
            }
            hotspots_->setCurrent(0);
        }}));
    hotspots_->setStretch(1);
    add(std::move(bar));
    auto details = std::make_unique<glw::Widget>();
    details->setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Horizontal, 6.0f));
    auto& detail = details->add(std::make_unique<glw::CheckBox>(glw::CheckBox::Props{
        .text = tr("Pure node details"), .checked = run_.profile() && run_.profile()->mode() == fg::ScriptProfile::Mode::IncludePure,
        .onToggled = [this](bool checked) {
            run_.startProfileInterval(checked ? fg::ScriptProfile::Mode::IncludePure : fg::ScriptProfile::Mode::ExecutionNodes);
            sync();
        }}));
    detail.setToolTip(tr("Start a new interval with pure input nodes timed separately."));
    auto& search = details->add(std::make_unique<glw::LineEdit>(glw::LineEdit::Props{
        .placeholder = tr("Search"), .onChanged = [this](const std::string& text) { chart_->setHighlight(text); }}));
    search.setStretch(1);
    add(std::move(details));
    summary_ = &add(std::make_unique<glw::Label>());
    summary_->setWrap(true);
    auto chart = std::make_unique<glw::FlameGraph>(glw::FlameGraph::Props{.icicle = true, .rootName = tr("Total (ms)"), .insertionOrder = true});
    chart_ = chart.get();
    auto scroll = std::make_unique<glw::ScrollArea>();
    scroll->setContent(std::move(chart));
    scroll->setStretch(1);
    add(std::move(scroll));
}
void ProfilerPanel::sync() {
    timer_.stop();
    if (!chart_ || !scheduler() || !visibleInTree()) return;
    refresh();
    if (run_.hasProfileTarget() || ((run_.state() == core::RunState::Running || run_.state() == core::RunState::Waiting) && !run_.isAttached()))
        timer_.start(*scheduler(), std::chrono::milliseconds(250), [this] { refresh(); }, true);
}
void ProfilerPanel::refresh() {
    auto current = run_.profile();
    bool reset = current != capture_;
    capture_ = std::move(current);
    if (!capture_) return;
    snapshot_ = capture_->snapshot();
    draw(reset);
}
void ProfilerPanel::draw(bool reset) {
    if (reset) {
        chart_->clear();
        displayed_.clear();
        ranked_.clear();
    }
    const auto& rows = snapshot_.rows;
    displayed_.resize(rows.size());
    // Preserve click-to-zoom while streaming: submit only new exclusive time on each path.
    for (size_t i = 1; i < rows.size(); ++i) {
        double value = waits_ ? rows[i].waitMs : rows[i].executionMs;
        double delta = value - displayed_[i];
        if (delta > 0) {
            std::vector<std::string> path;
            for (size_t at = i; at; at = rows[at].parent) path.push_back(rows[at].label);
            std::reverse(path.begin(), path.end());
            chart_->addStack(path, delta);
            displayed_[i] = value;
        }
    }
    const float height = 24.0f + 18.0f * static_cast<float>(chart_->depth() + 1);
    if (chart_->minimumSize().height != height) chart_->setMinimumSize({0, height});
    summary_->setText(!snapshot_.started ?
        (run_.hasProfileTarget() ? tr("Waiting for the host script to run.") : run_.isAttached() ? tr("Run a script in Studio to profile it.") :
         run_.isActive() ? tr("Waiting for the VM…") : tr("Run a script to start recording.")) :
        (waits_ ? tr("Suspended time: {ms} ms · overlapping waits add") :
                  tr("Execution: {ms} ms · wider frames took more time")).arg("ms", number(chart_->total())));
    if (hotspots_->isOpen()) return;
    auto inclusive = displayed_;
    for (size_t i = rows.size(); i > 1; --i) inclusive[rows[i - 1].parent] += inclusive[i - 1];
    struct Cost { size_t row; double self = 0, total = 0; uint64_t calls = 0; };
    std::map<std::pair<std::string, fg::NodeId>, Cost> costs;
    for (size_t i = 1; i < rows.size(); ++i) {
        const auto& row = rows[i];
        if (!row.node || inclusive[i] <= 0) continue;
        auto& cost = costs.try_emplace({row.graph, row.node}, Cost{i}).first->second;
        cost.self += displayed_[i];
        cost.calls += row.calls;
        // The outer activation already includes the elapsed time of a recursive call to the same node.
        size_t at = row.parent;
        while (at && (rows[at].node != row.node || rows[at].graph != row.graph)) at = rows[at].parent;
        if (!at) cost.total += inclusive[i];
    }
    std::vector<Cost> ranked;
    for (const auto& entry : costs)
        if (entry.second.self > 0) ranked.push_back(entry.second);
    constexpr size_t maxHotspots = 10;
    const auto count = std::min(ranked.size(), maxHotspots);
    std::partial_sort(ranked.begin(), ranked.begin() + count, ranked.end(), [](const Cost& a, const Cost& b) {
        return a.self != b.self ? a.self > b.self : a.row < b.row;
    });
    ranked.resize(count);
    std::vector<glw::LocalizedText> items{tr("Hotspots")};
    ranked_.clear();
    const bool includesInputs = !waits_ && capture_ && capture_->mode() == fg::ScriptProfile::Mode::ExecutionNodes;
    for (const Cost& cost : ranked) {
        const auto& row = rows[cost.row];
        ranked_.push_back(cost.row);
        items.push_back((includesInputs ? tr("{node} · with inputs {self} ms ({percent}%) · total {total} ms · runs {calls}") :
                                          tr("{node} · self {self} ms ({percent}%) · total {total} ms · runs {calls}"))
            .arg("node", row.graph + " / " + row.label).arg("self", number(cost.self))
            .arg("percent", number(100 * cost.self / chart_->total())).arg("total", number(cost.total))
            .arg("calls", std::to_string(cost.calls)));
    }
    hotspots_->setItems(std::move(items));
}
} // namespace fged::gl
