// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
// Running scripts without blocking the caller.
//
//   Executor       cooperative scheduler. The host calls pump() from its own loop (game frame, Qt timer, ...);
//                  every call advances Delay nodes and runs each ready task for a bounded number of nodes.
//                  Single threaded: never call it from two threads.
//   Both can run SERIALLY (setSerial / AsyncExecutor::Options): one task at a time, in the order the events were posted. See Executor::setSerial.
//   AsyncExecutor  an Executor that lives on a thread of its own. Events are posted from any thread, results
//                  and log lines arrive through callbacks (on the worker thread), and the script can be paused,
//                  stepped or stopped from outside. Use it when a blocked script or a slow native function must
//                  never freeze the host (editors, servers). Programs that only want to run a script to the end
//                  can keep using Instance::callEvent directly.
#include <FlowGraph/Export.hpp>
#include <FlowGraph/Vm.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace fg {

class FG_CORE_EXPORT Executor {
public:
    using Handle = uint64_t;
    struct Completion {
        Handle handle = 0;
        std::string name;               // event / function that was run
        RunResult result;
        std::shared_ptr<void> context;
    };
    using CompletionHandler = std::function<void(const Completion&)>;

    explicit Executor(std::shared_ptr<const Program> program, DebugHooks* hooks = nullptr);

    // Serial mode (off by default): ONE task at a time. The events that are posted wait in a queue, in the order they were posted, and the next
    // one starts when the previous task has ended; a task that waits (Delay...) or is stopped by a debugger holds the others up. So a
    // script is followed from its first node to its last for one event before the next event begins: a breakpoint stops the whole
    // sequence, and stepping to the end of the script goes on with the next event. The variables of the instance are shared, as always:
    // with serial tasks a script can count, sum or keep the last value without any two handlers touching them at the same time.
    // Without it all posted tasks run together, each a slice at a time. Switching it on or off while tasks are queued is allowed.
    void setSerial(bool on) { serial_ = on; }
    bool serial() const { return serial_; }

    Instance& instance() { return *inst_; }
    const Instance& instance() const { return *inst_; }

    // Queue an event / function call. Returns 0 (and sets `error`) when it cannot be started. `forced` lets a
    // wrapper choose the handle (AsyncExecutor hands out handles before the worker thread sees the request).
    // An optional event context temporarily supplies Instance::userData() during this task, including after a wait.
    // In serial mode a waiting context yields to other contexts (e.g. a modal window). A breakpoint stops them all.
    Handle postEvent(const std::string& name, std::vector<Value> args = {}, std::string* error = nullptr, Handle forced = 0,
                     std::shared_ptr<void> context = {});
    void abortContext(const std::shared_ptr<void>& context);
    Handle postFunction(const std::string& name, std::vector<Value> args = {}, std::string* error = nullptr, Handle forced = 0);
    void setCompletionHandler(CompletionHandler h) { completion_ = std::move(h); }
    // Called when a task whose wait ended is about to run again.
    void setWakeHandler(std::function<void(Handle)> h) { wake_ = std::move(h); }

    struct PumpStats {
        size_t ran = 0;                 // tasks that executed nodes in this call
        size_t waiting = 0;             // tasks suspended by Delay and similar nodes
        size_t paused = 0;              // tasks stopped by the debugger
        double nextWake = -1;           // seconds until the next timed wait ends (-1 = none)
        bool runnable = false;          // more work is ready right now
    };
    // Advances waits by `dt` seconds, then lets every ready task execute up to `nodesPerTask` nodes.
    PumpStats pump(double dt, uint64_t nodesPerTask = 2000);

    // Hot reload (see Instance::reload): the instance goes on with `program` and keeps its variables. Queued, waiting and paused tasks
    // are aborted and reported to the completion handler before this returns; events posted afterwards run the new program.
    ReloadReport reload(std::shared_ptr<const Program> program);

    // Debugging: a paused task stays paused until it is resumed (after Debugger::command chose how).
    void resume(Handle h);
    void abort(Handle h);
    void abortAll();
    std::shared_ptr<Task> task(Handle h) const;
    Handle handleOf(const Task* t) const;
    bool idle() const { return entries_.empty(); }       // nothing queued, running, waiting or paused
    bool hasRunnable() const;

private:
    struct Entry {
        Handle handle = 0;
        std::string name;
        std::shared_ptr<Task> task;
        bool resume = false;
        std::shared_ptr<void> context;
    };
    Handle add(std::shared_ptr<Task> t, const std::string& name, Handle forced);
    void finish(size_t index);
    size_t serialIndex() const;
    void runEntry(Entry& entry, uint64_t limit);
    void pumpSerial(PumpStats& st, uint64_t nodesPerTask);

    std::shared_ptr<const Program> program_;
    std::unique_ptr<Instance> inst_;
    std::vector<Entry> entries_;
    CompletionHandler completion_;
    std::function<void(Handle)> wake_;
    Handle next_ = 1;
    bool serial_ = false;
};

class FG_CORE_EXPORT AsyncExecutor {
public:
    using Handle = Executor::Handle;
    // All callbacks run on the worker thread: marshal them to your own thread (e.g. QMetaObject::invokeMethod).
    struct Callbacks {
        std::function<void(const Executor::Completion&)> completed;
        std::function<void(LogLevel, const std::string&)> log;
        std::function<void(Handle, TaskState)> taskState;        // paused / waiting / finished ...
        std::function<void(const std::string& graph, NodeId from, int execOut, NodeId to)> linkFired;
    };

    struct Options {
        bool serial = false;           // one task at a time, in the order the events were posted (see Executor::setSerial)
        Options() {}                   // GCC rejects the implicit default ctor here: a default member initializer in a
                                        // nested class can't be used by a default argument of the enclosing class.
    };

    // `debugger` (optional, not owned) keeps its breakpoints across runs; its callbacks are taken over.
    AsyncExecutor(std::shared_ptr<const Program> program, Callbacks callbacks = {}, Debugger* debugger = nullptr, Options options = {});
    ~AsyncExecutor();
    AsyncExecutor(const AsyncExecutor&) = delete;
    AsyncExecutor& operator=(const AsyncExecutor&) = delete;

    // Thread safe. A request that cannot be started is reported through Callbacks::completed (state Failed).
    Handle postEvent(const std::string& name, std::vector<Value> args = {}, std::shared_ptr<void> context = {});
    // Stop all pending events and remove the timers of one event source.
    void removeContext(std::shared_ptr<void> context);
    Handle postFunction(const std::string& name, std::vector<Value> args = {});

    // Named events scheduled on the worker. At most one invocation per timer can be queued or running.
    // A zero interval makes the timer due on every worker pass where it has no pending invocation.
    // Configuring an active timer restarts its countdown. Stopping a timer leaves a dispatched handler alone.
    void configureEventTimer(const std::string& name, std::chrono::steady_clock::duration interval, bool repeat, std::shared_ptr<void> context = {});
    void startEventTimer(const std::string& name, bool restart = true, std::shared_ptr<void> context = {});
    void stopEventTimer(const std::string& name, std::shared_ptr<void> context = {});
    void stopEventTimers();
    // Pause delivery while the host catches up. Deadlines and explicit start/stop commands are preserved.
    void suspendEventTimers(bool suspended);

    void pause(Handle h);                            // stop before the next node
    void resume(Handle h);
    void step(Handle h, Debugger::Command cmd);      // StepInto / StepOver / StepOut
    void abort(Handle h);
    void abortAll();
    void setScriptProfile(std::shared_ptr<ScriptProfile> profile);
    void setSerial(bool on);                         // see Executor::setSerial
    // Hot reload on the worker, between two slices (see Executor::reload). Thread safe; do not call it from a callback.
    ReloadReport reload(std::shared_ptr<const Program> program);
    void setStepDelay(int milliseconds);             // slow motion: one node per task every `milliseconds`

    // Runs `fn` on the worker thread between two slices and waits for it. This is the safe way to look at
    // tasks, frames and variables while the script is paused or waiting. Do not call it from a callback.
    bool inspect(const std::function<void(Executor&)>& fn);
    bool waitIdle(int timeoutMs = -1);               // until every posted task has finished
    bool idle() const { return idle_.load(); }
    Debugger& debugger() { return *debugger_; }
    // Aborts all tasks and joins the worker. Called by the destructor.
    void stop();

private:
    using Clock = std::chrono::steady_clock;
    struct EventTimer {
        Clock::duration interval{};
        std::optional<Clock::time_point> deadline;
        Handle pending = 0;
        bool repeat = false;
    };

    void run();
    void post(std::function<void()> cmd);
    void notifyWorker();               // called under mu_
    bool queueEvent(const std::string& name, std::vector<Value> args, Handle handle, const std::shared_ptr<void>& context);
    std::optional<Clock::time_point> nextEventTimer() const;
    void dispatchEventTimers(Clock::time_point now);

    std::unique_ptr<Debugger> ownedDebugger_;
    Debugger* debugger_;
    Callbacks cb_;
    Executor exec_;
    std::map<std::pair<std::string, std::shared_ptr<void>>, EventTimer> eventTimers_;
    bool timersSuspended_ = false;
    std::thread thread_;
    std::mutex mu_;
    std::condition_variable cv_, idleCv_;
#ifdef _WIN32
    class TimerWait;
    std::unique_ptr<TimerWait> timerWait_;
#endif
    std::deque<std::function<void()>> cmds_;
    bool stop_ = false;
    std::atomic<bool> idle_{true};
    std::atomic<int> delayMs_{0};
    std::atomic<Handle> nextHandle_{1};
};

} // namespace fg
