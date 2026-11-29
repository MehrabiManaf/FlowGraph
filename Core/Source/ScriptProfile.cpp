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
    if (parent == maxRows) return maxRows;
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
    for (size_t depth = 2; depth <= task.depth(); ++depth)
        parent = callPath(parent, task, depth);
    if (leaf) parent = child(parent, *task.frame(task.depth() - 1).graph, leaf);
    return parent;
}

size_t ScriptProfile::callPath(size_t parent, const Task& task, size_t depth) {
    const int caller = task.frame(depth - 1).callerNode;
    if (caller < 0) return parent;
    const auto& graph = *task.frame(depth - 2).graph;
    return child(parent, graph, &graph.nodes[size_t(caller)]);
}

void ScriptProfile::Slice::enterFrame(const Frame& frame) {
    if (root_ == 0) root_ = capture_->child(0, *task_.frame(0).graph, nullptr);
    const size_t depth = task_.depth();
    parent_ = callers_.empty() ? root_ : callers_.back();
    while (callers_.size() + 1 < depth) {
        parent_ = capture_->callPath(parent_, task_, callers_.size() + 2);
        callers_.push_back(parent_);
    }
    frame_ = &frame;
}

void ScriptProfile::Slice::frameReturned() {
    // A frame can finish without running a node in this slice.
    if (!callers_.empty() && callers_.size() + 1 == task_.depth()) callers_.pop_back();
    frame_ = nullptr;
}

void ScriptProfile::Slice::nodeFinished(size_t row, bool waiting, Clock::time_point now) {
    if (waiting) capture_->beginWait(task_.id(), row, now);
    capture_->publish(false, now);
}

void ScriptProfile::Slice::finish() {
    capture_->publish(task_.state() != TaskState::Ready);
}

ScriptProfile::Scope ScriptProfile::timePure(const Frame& frame, const CompiledNode& node) {
    return Scope(*this, child(active_->row, *frame.graph, &node));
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
    profile.dirty_ = true;
    if (parent) parent->children += elapsed;
    profile.active_ = parent;
}
void ScriptProfile::beginWait(int task, size_t row, Clock::time_point now) {
    dirty_ |= waits_.try_emplace(task, Wait{row, now}).second;
}
void ScriptProfile::endWait(int task) {
    auto it = waits_.find(task);
    if (it == waits_.end()) return;
    const auto now = Clock::now();
    rows_[it->second.row].waitMs += milliseconds(now - it->second.start);
    waits_.erase(it);
    dirty_ = true;
    publish(true, now);
}
void ScriptProfile::endCapture() {
    const auto now = Clock::now();
    for (const auto& [task, wait] : waits_)
        rows_[wait.row].waitMs += milliseconds(now - wait.start);
    dirty_ |= !waits_.empty();
    waits_.clear();
    publish(true, now);
}
void ScriptProfile::publish(bool force, Clock::time_point now) {
    if (!dirty_ || (!force && now < nextPublish_)) return;
    auto publication = std::make_shared<const Publication>(Publication{rows_, waits_});
    {
        std::lock_guard lock(mutex_);
        published_.swap(publication);
    }
    nextPublish_ = now + std::chrono::milliseconds(200);
    dirty_ = false;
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
