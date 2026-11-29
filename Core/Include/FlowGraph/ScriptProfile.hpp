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
struct Frame;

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
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
        ~Scope();
    };
    // Interpreter-thread state for one run slice. Frame addresses can be reused after a return.
    class Slice {
    public:
        Slice(ScriptProfile* capture, const Task& task) : capture_(capture), task_(task) {}
        void frameReturned();
        template<class Execute>
        void execute(const Frame& frame, const CompiledGraph& graph, const CompiledNode& node, Execute&& executeNode) {
            if (frame_ != &frame) enterFrame(frame);
            const auto row = capture_->child(parent_, graph, &node);
            bool waiting;
            {
                Scope timing(*capture_, row);
                waiting = executeNode();
            }
            const auto now = capture_->lastNodeEnd_;
            if (waiting || now >= capture_->nextPublish_) nodeFinished(row, waiting, now);
        }
        void finish();

    private:
        void enterFrame(const Frame& frame);
        void nodeFinished(size_t row, bool waiting, Clock::time_point now);
        ScriptProfile* capture_;
        const Task& task_;
        size_t root_ = 0;
        std::vector<size_t> callers_;
        const Frame* frame_ = nullptr;
        size_t parent_ = 0;
    };
    Scope timePure(const Frame& frame, const CompiledNode& node);
    size_t child(size_t parent, const CompiledGraph& graph, const CompiledNode* node);
    size_t callPath(size_t parent, const Task& task, size_t depth);
    size_t path(const Task& task, const CompiledNode* leaf);
    void beginWait(int task, size_t row, Clock::time_point now);
    void endWait(int task);
    void endCapture();
    void publish(bool force, Clock::time_point now = Clock::now());
    const Mode mode_;
    Clock::time_point lastNodeEnd_{};
    bool dirty_ = true;
    struct CachedChild { size_t parent = 0; const CompiledNode* node = nullptr; size_t row = 0; };
    std::array<CachedChild, 64> recent_{};
    Scope* active_ = nullptr;
    std::map<std::tuple<size_t, const CompiledGraph*, int>, size_t> indices_;
    std::vector<Row> rows_{Row{}};
    std::map<int, Wait> waits_;
    Clock::time_point nextPublish_{};
    struct Publication {
        std::vector<Row> rows;
        std::map<int, Wait> waits;
    };
    mutable std::mutex mutex_;
    std::shared_ptr<const Publication> published_;
};
} // namespace fg
