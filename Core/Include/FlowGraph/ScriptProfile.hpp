// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraph/Program.hpp>
#include <array>
#include <chrono>
#include <map>
#include <tuple>
#include <memory>
#include <mutex>

namespace fg {
class Task;
class Instance;

// One capture on one interpreter worker. snapshot() may be called from the UI thread.
class FG_CORE_EXPORT ScriptProfile {
public:
    enum class Mode { ExecutionNodes, IncludePure };
    explicit ScriptProfile(Mode mode = Mode::ExecutionNodes) : mode_(mode) {}
    Mode mode() const { return mode_; }
    struct Row {
        size_t parent = 0;      // index in rows; row zero is the invisible root
        std::string label;
        std::string graph;
        NodeId node = 0;
        uint64_t calls = 0;    // evaluations, including continuation re-entries
        double executionMs = 0, waitMs = 0;  // exclusive elapsed times
    };
    struct Snapshot {
        bool started = false;
        std::vector<Row> rows;
    };
    Snapshot snapshot() const;

private:
    friend class Task;
    friend class Instance;
    using Clock = std::chrono::steady_clock;
    struct Wait { size_t row; Clock::time_point start; };
    struct Scope {
        ScriptProfile& profile;
        size_t row;
        Scope* parent;
        Clock::time_point start;
        Clock::duration children{};
        Scope(ScriptProfile& p, size_t index);
        ~Scope();
    };
    size_t child(size_t parent, const CompiledGraph& graph, const CompiledNode* node);
    size_t path(const Task& task, const CompiledNode* leaf);
    void beginWait(int task, size_t row);
    void endWait(int task);
    void publish(bool force, Clock::time_point now = Clock::now());
    const Mode mode_;
    Clock::time_point lastNodeEnd_{};
    struct CachedChild { size_t parent = 0; const CompiledNode* node = nullptr; size_t row = 0; };
    std::array<CachedChild, 64> recent_{};
    Scope* active_ = nullptr;
    std::map<std::tuple<size_t, const CompiledGraph*, int>, size_t> indices_;
    std::vector<Row> rows_{Row{}};
    std::map<int, Wait> waits_;
    Clock::time_point publishedAt_{};
    struct Publication {
        std::vector<Row> rows;
        std::map<int, Wait> waits;
    };
    mutable std::mutex mutex_;
    std::shared_ptr<const Publication> published_;
};
} // namespace fg
