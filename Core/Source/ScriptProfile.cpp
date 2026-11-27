// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <FlowGraph/ScriptProfile.hpp>
#include <FlowGraph/Vm.hpp>

namespace fg {
namespace {
double milliseconds(std::chrono::steady_clock::duration duration) {
    return std::chrono::duration<double, std::milli>(duration).count();
}
}

size_t ScriptProfile::child(size_t parent, const CompiledGraph& graph, const CompiledNode* node) {
    // Recursive call sites can generate exponentially many different stacks. Bound the capture, keeping their time.
    constexpr size_t maxRows = 16384;
    // Most loops revisit a handful of nodes under the same caller.
    auto& cached = recent_[(parent + (node ? size_t(node->index) : 0)) % recent_.size()];
    if (node && cached.node == node && cached.parent == parent) return cached.row;
    auto key = std::make_tuple(parent, &graph, node ? node->index : -1);
    if (auto found = indices_.find(key); found != indices_.end()) {
        if (node) cached = {parent, node, found->second};
        return found->second;
    }
    if (rows_.size() >= maxRows) {
        if (rows_.size() == maxRows) rows_.push_back({0, "Other call paths (capture limit)", {}});
        return maxRows;
    }
    size_t index = rows_.size();
    std::string label = graph.name;
    if (node) {
        label = node->op == NodeOp::FunctionEntry ? "Entry" : (node->title.empty() ? node->defId : node->title);
        label += " #" + std::to_string(node->id);
    }
    rows_.push_back({parent, std::move(label), graph.name, node ? node->id : 0});
    indices_.emplace(key, index);
    if (node) cached = {parent, node, index};
    return index;
}

size_t ScriptProfile::path(const Task& task, const CompiledNode* leaf) {
    size_t parent = child(0, *task.frame(0).graph, nullptr);
    for (size_t i = 0; i < task.depth(); ++i) {
        const Frame& frame = task.frame(i);
        if (i + 1 < task.depth()) {
            int caller = task.frame(i + 1).callerNode;
            if (caller >= 0) parent = child(parent, *frame.graph, &frame.graph->nodes[size_t(caller)]);
        } else if (leaf) parent = child(parent, *frame.graph, leaf);
    }
    return parent;
}

ScriptProfile::Scope::Scope(ScriptProfile& p, size_t index)
    : profile(p), row(index), parent(p.active_), start(Clock::now()) {
    p.active_ = this;
    ++p.rows_[row].calls;
}
ScriptProfile::Scope::~Scope() {
    profile.lastNodeEnd_ = Clock::now();
    auto elapsed = profile.lastNodeEnd_ - start;
    profile.rows_[row].executionMs += milliseconds(elapsed - children);
    if (parent) parent->children += elapsed;
    profile.active_ = parent;
}
void ScriptProfile::beginWait(int task, size_t row) {
    waits_.try_emplace(task, Wait{row, Clock::now()});
}
void ScriptProfile::endWait(int task) {
    auto it = waits_.find(task);
    if (it == waits_.end()) return;
    rows_[it->second.row].waitMs += milliseconds(Clock::now() - it->second.start);
    waits_.erase(it);
    publish(true);
}
void ScriptProfile::publish(bool force, Clock::time_point now) {
    if (!force && now - publishedAt_ < std::chrono::milliseconds(200)) return;
    auto publication = std::make_shared<const Publication>(Publication{rows_, waits_});
    {
        std::lock_guard lock(mutex_);
        published_.swap(publication);
    }
    publishedAt_ = now;
}
ScriptProfile::Snapshot ScriptProfile::snapshot() const {
    std::shared_ptr<const Publication> publication;
    Clock::time_point now;
    {
        std::lock_guard lock(mutex_);
        publication = published_;
        now = Clock::now();
    }
    if (!publication) return {};
    Snapshot result{true, publication->rows};
    for (const auto& [task, wait] : publication->waits)
        result.rows[wait.row].waitMs += milliseconds(now - wait.start);
    return result;
}
} // namespace fg
