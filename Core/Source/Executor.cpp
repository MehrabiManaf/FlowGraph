// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <FlowGraph/Executor.hpp>

#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <unordered_set>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace fg {

// ====================================================================== Executor
Executor::Executor(std::shared_ptr<const Program> program, DebugHooks* hooks) : program_(std::move(program)) {
    inst_ = std::make_unique<Instance>(program_);
    if (hooks) inst_->setDebugHooks(hooks);
}

Executor::Handle Executor::add(std::shared_ptr<Task> t, const std::string& name, Handle forced) {
    Entry e;
    e.handle = forced ? forced : next_++;
    if (forced && forced >= next_) next_ = forced + 1;
    e.name = name;
    e.task = std::move(t);
    entries_.push_back(std::move(e));
    return entries_.back().handle;
}

Executor::Handle Executor::postEvent(const std::string& name, std::vector<Value> args, std::string* error, Handle forced, std::shared_ptr<void> context) {
    auto t = inst_->startEvent(name, std::move(args), error);
    if (!t) return 0;
    const auto handle = add(std::move(t), name, forced);
    entries_.back().context = std::move(context);
    return handle;
}

Executor::Handle Executor::postFunction(const std::string& name, std::vector<Value> args, std::string* error, Handle forced) {
    auto t = inst_->startFunction(name, std::move(args), error);
    return t ? add(std::move(t), name, forced) : 0;
}

size_t Executor::serialIndex() const {
    if (entries_.empty()) return 0;
    // The normal serial queue (one source) only needs to inspect its head.
    if (!entries_.front().context) {
        const auto& e = entries_.front();
        return e.task->state() == TaskState::Ready || e.resume || e.task->done() ? 0 : entries_.size();
    }
    // A breakpoint in any window freezes the entire queue, including tasks
    // whose wait expires while another window is paused.
    for (size_t i = 0; i < entries_.size(); ++i) {
        const auto& e = entries_[i];
        if (e.task->state() == TaskState::Paused) return e.resume ? i : entries_.size();
        if (e.task->done()) return i;
    }
    if (entries_.front().task->state() == TaskState::Ready) return 0;
    if (entries_.size() == 1) return entries_.size();

    // A dialog can service events while its owner is waiting for an answer.
    // Preserve FIFO order within each source even if it posted many events.
    std::unordered_set<const void*> waiting;
    for (size_t i = 0; i < entries_.size(); ++i) {
        const auto& e = entries_[i];
        if (e.task->state() == TaskState::Waiting) waiting.insert(e.context.get());
        else if (e.task->state() == TaskState::Ready && !waiting.contains(e.context.get())) return i;
    }
    return entries_.size();
}

void Executor::runEntry(Entry& entry, uint64_t limit) {
    entry.resume = false;
    auto task = entry.task;
    if (!entry.context) { task->run(limit); return; }
    struct Restore {
        Instance& instance;
        void* previous;
        ~Restore() { instance.setUserData(previous); }
    } restore{*inst_, inst_->userData()};
    inst_->setUserData(entry.context.get());
    task->run(limit);
}

bool Executor::hasRunnable() const {
    if (serial_) return serialIndex() < entries_.size();
    for (auto& e : entries_) {
        TaskState s = e.task->state();
        if (s == TaskState::Ready || (s == TaskState::Paused && e.resume)) return true;
    }
    return false;
}

void Executor::finish(size_t index) {
    Completion c;
    c.handle = entries_[index].handle;
    c.name = entries_[index].name;
    c.result = entries_[index].task->result();
    c.context = entries_[index].context;
    entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(index));
    if (completion_) completion_(c);
}

// Serial mode: run the oldest eligible task. A task that has ended makes room for the next one in the same call (so
// tasks that end at once, or were aborted, do not cost a call each), up to a limit that keeps the thread responsive.
void Executor::pumpSerial(PumpStats& st, uint64_t nodesPerTask) {
    constexpr int kBatch = 64;
    for (int i = 0; i < kBatch && !entries_.empty(); ++i) {
        const auto index = serialIndex();
        if (index == entries_.size()) break;
        auto& front = entries_[index];
        const Handle h = front.handle;
        if (!front.task->done()) {
            runEntry(front, nodesPerTask);
            ++st.ran;
        }
        auto it = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.handle == h; });
        if (it == entries_.end()) continue;           // a completion handler removed it
        if (!it->task->done()) break;                 // it waits, is stopped, or used its slice: the others wait for it
        finish(static_cast<size_t>(it - entries_.begin()));
    }
}

Executor::PumpStats Executor::pump(double dt, uint64_t nodesPerTask) {
    PumpStats st;
    for (auto& t : inst_->advanceWaits(dt))
        if (wake_) wake_(handleOf(t.get()));
    // work on a snapshot of the handles: completion handlers may post or abort tasks
    std::vector<Handle> order;
    if (serial_) pumpSerial(st, nodesPerTask);
    else for (auto& e : entries_) order.push_back(e.handle);
    for (Handle h : order) {
        auto it = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.handle == h; });
        if (it == entries_.end()) continue;
        TaskState s = it->task->state();
        if (s == TaskState::Ready || (s == TaskState::Paused && it->resume)) {
            runEntry(*it, nodesPerTask);
            ++st.ran;
        }
        it = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.handle == h; });
        if (it != entries_.end() && it->task->done()) finish(static_cast<size_t>(it - entries_.begin()));
    }
    for (auto& e : entries_) {
        TaskState s = e.task->state();
        if (s == TaskState::Waiting) ++st.waiting;
        else if (s == TaskState::Paused) ++st.paused;
    }
    st.nextWake = inst_->nextWakeIn();
    st.runnable = hasRunnable();
    return st;
}

ReloadReport Executor::reload(std::shared_ptr<const Program> program) {
    std::vector<Handle> old;
    for (auto& e : entries_) old.push_back(e.handle);
    ReloadReport r = inst_->reload(program);
    if (!r.ok()) return r;
    program_ = std::move(program);
    // the tasks of the old program were aborted: report them now (a completion handler may already post events to the new one)
    for (Handle h : old) {
        auto it = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.handle == h; });
        if (it != entries_.end()) finish(static_cast<size_t>(it - entries_.begin()));
    }
    return r;
}

void Executor::resume(Handle h) {
    for (auto& e : entries_)
        if (e.handle == h) e.resume = true;
}

void Executor::abort(Handle h) {
    for (auto& e : entries_)
        if (e.handle == h) e.task->abort();
    // aborted tasks are reported by the next pump()
}

void Executor::abortContext(const std::shared_ptr<void>& context) {
    for (auto& e : entries_) if (e.context == context) e.task->abort();
}

void Executor::abortAll() {
    for (auto& e : entries_) e.task->abort();
}

std::shared_ptr<Task> Executor::task(Handle h) const {
    for (auto& e : entries_)
        if (e.handle == h) return e.task;
    return nullptr;
}

Executor::Handle Executor::handleOf(const Task* t) const {
    for (auto& e : entries_)
        if (e.task.get() == t) return e.handle;
    return 0;
}

// ====================================================================== AsyncExecutor
#ifdef _WIN32
// The standard condition-variable wait on Windows rounds the delay to milliseconds.
// An interruptible high-resolution wait preserves short script timer deadlines.
class AsyncExecutor::TimerWait {
public:
    ~TimerWait() {
        if (wake_) CloseHandle(wake_);
        if (timer_) CloseHandle(timer_);
    }

    void notify() const { if (wake_ && timer_) SetEvent(wake_); }

    bool waitUntil(std::unique_lock<std::mutex>& lock, Clock::time_point deadline) const {
        if (!wake_ || !timer_) return false;
        using NativeDuration = std::chrono::duration<std::int64_t, std::ratio<1, 10000000>>;
        const auto remaining = std::chrono::ceil<NativeDuration>(deadline - Clock::now());
        if (remaining <= NativeDuration::zero()) return true;
        LARGE_INTEGER due;
        due.QuadPart = -remaining.count();
        ResetEvent(wake_);
        if (!SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) return false;
        const HANDLE handles[] = {wake_, timer_};
        lock.unlock();
        const DWORD result = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        if (result != WAIT_OBJECT_0 + 1) CancelWaitableTimer(timer_);
        lock.lock();
        return result != WAIT_FAILED;
    }

private:
#ifdef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
    HANDLE timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                          SYNCHRONIZE | TIMER_MODIFY_STATE);
#else
    HANDLE timer_ = nullptr;
#endif
    HANDLE wake_ = timer_ ? CreateEventW(nullptr, FALSE, FALSE, nullptr) : nullptr;
};
#endif

AsyncExecutor::AsyncExecutor(std::shared_ptr<const Program> program, Callbacks callbacks, Debugger* debugger, Options options)
    : debugger_(debugger), cb_(std::move(callbacks)), exec_(std::move(program), nullptr) {
    exec_.setSerial(options.serial);
    if (!debugger_) {
        ownedDebugger_ = std::make_unique<Debugger>();
        debugger_ = ownedDebugger_.get();
    }
    exec_.instance().setDebugHooks(debugger_);
    if (cb_.log) exec_.instance().setLogHandler(cb_.log);
    debugger_->linkFired = cb_.linkFired;
    debugger_->taskStateChanged = [this](Task& t) {
        if (cb_.taskState) cb_.taskState(exec_.handleOf(&t), t.state());
    };
    exec_.setCompletionHandler([this](const Executor::Completion& c) {
        if (const auto found = eventTimers_.find({c.name, c.context}); found != eventTimers_.end() && found->second.pending == c.handle) {
            auto& timer = found->second;
            timer.pending = 0;
            if (c.result.state == TaskState::Failed) timer.deadline.reset();
            else if (timer.repeat && timer.deadline && timer.interval != Clock::duration::zero()) {
                const auto now = Clock::now();
                if (*timer.deadline < now && now - *timer.deadline >= timer.interval)
                    timer.deadline = now + timer.interval;
            }
        }
        if (cb_.completed) cb_.completed(c);
    });
    exec_.setWakeHandler([this](Handle h) {
        if (cb_.taskState) cb_.taskState(h, TaskState::Running);
    });
    thread_ = std::thread([this] { run(); });
}

AsyncExecutor::~AsyncExecutor() {
    stop();
    // the debugger outlives us when it is external: do not leave callbacks that point to this object
    debugger_->linkFired = nullptr;
    debugger_->taskStateChanged = nullptr;
}

void AsyncExecutor::post(std::function<void()> cmd) {
    std::lock_guard lk(mu_);
    if (stop_) return;
    idle_ = false;
    cmds_.push_back(std::move(cmd));
    notifyWorker();
}

void AsyncExecutor::notifyWorker() {
#ifdef _WIN32
    if (timerWait_) timerWait_->notify();
#endif
    cv_.notify_all();
}

AsyncExecutor::Handle AsyncExecutor::postEvent(const std::string& name, std::vector<Value> args, std::shared_ptr<void> context) {
    Handle h = nextHandle_++;
    post([this, h, name, args = std::move(args), context = std::move(context)]() mutable {
        queueEvent(name, std::move(args), h, context);
    });
    return h;
}

bool AsyncExecutor::queueEvent(const std::string& name, std::vector<Value> args, Handle handle, const std::shared_ptr<void>& context) {
    std::string error;
    if (exec_.postEvent(name, std::move(args), &error, handle, context)) return true;
    if (cb_.completed) {
        Executor::Completion completion;
        completion.handle = handle;
        completion.context = context;
        completion.name = name;
        completion.result.state = TaskState::Failed;
        completion.result.error = std::move(error);
        cb_.completed(completion);
    }
    return false;
}

void AsyncExecutor::removeContext(std::shared_ptr<void> context) {
    if (!context) return;
    post([this, context = std::move(context)] {
        std::erase_if(eventTimers_, [&](const auto& item) { return item.first.second == context; });
        exec_.abortContext(context);
    });
}

void AsyncExecutor::configureEventTimer(const std::string& name, Clock::duration interval, bool repeat, std::shared_ptr<void> context) {
    if (interval < Clock::duration::zero()) throw std::invalid_argument("Event timer interval cannot be negative.");
    post([this, name, interval, repeat, context] {
        auto& timer = eventTimers_[{name, context}];
        timer.interval = interval;
        timer.repeat = repeat;
        if (timer.deadline) timer.deadline = Clock::now() + interval;
    });
}

void AsyncExecutor::startEventTimer(const std::string& name, bool restart, std::shared_ptr<void> context) {
    post([this, name, restart, context] {
        const auto found = eventTimers_.find({name, context});
        if (found == eventTimers_.end()) return;
        auto& timer = found->second;
        if (restart || !timer.deadline) timer.deadline = Clock::now() + timer.interval;
    });
}

void AsyncExecutor::stopEventTimer(const std::string& name, std::shared_ptr<void> context) {
    post([this, name, context] {
        if (const auto found = eventTimers_.find({name, context}); found != eventTimers_.end()) found->second.deadline.reset();
    });
}

void AsyncExecutor::stopEventTimers() {
    post([this] {
        for (auto& [name, timer] : eventTimers_) timer.deadline.reset();
    });
}

void AsyncExecutor::suspendEventTimers(bool suspended) {
    post([this, suspended] { timersSuspended_ = suspended; });
}

std::optional<AsyncExecutor::Clock::time_point> AsyncExecutor::nextEventTimer() const {
    if (timersSuspended_) return {};
    std::optional<Clock::time_point> earliest;
    for (const auto& [name, timer] : eventTimers_)
        if (!timer.pending && timer.deadline && (!earliest || *timer.deadline < *earliest)) earliest = timer.deadline;
    return earliest;
}

void AsyncExecutor::dispatchEventTimers(Clock::time_point now) {
    if (timersSuspended_) return;
    for (auto& [name, timer] : eventTimers_) {
        if (timer.pending || !timer.deadline || *timer.deadline > now) continue;
        if (!timer.repeat) timer.deadline.reset();
        else if (timer.interval != Clock::duration::zero()) {
            *timer.deadline += timer.interval;
            if (*timer.deadline <= now) timer.deadline = now + timer.interval;
        }
        idle_ = false;
        timer.pending = nextHandle_++;
        if (!queueEvent(name.first, {}, timer.pending, name.second)) {
            timer.pending = 0;
            timer.deadline.reset();
        }
    }
}

AsyncExecutor::Handle AsyncExecutor::postFunction(const std::string& name, std::vector<Value> args) {
    Handle h = nextHandle_++;
    post([this, h, name, args = std::move(args)]() mutable {
        std::string err;
        if (!exec_.postFunction(name, std::move(args), &err, h)) {
            Executor::Completion c;
            c.handle = h;
            c.name = name;
            c.result.state = TaskState::Failed;
            c.result.error = err;
            if (cb_.completed) cb_.completed(c);
        }
    });
    return h;
}

void AsyncExecutor::pause(Handle h) {
    post([this, h] {
        if (auto t = exec_.task(h)) debugger_->command(*t, Debugger::Command::Pause);
    });
}

void AsyncExecutor::resume(Handle h) {
    post([this, h] {
        if (auto t = exec_.task(h)) {
            debugger_->command(*t, Debugger::Command::Continue);
            exec_.resume(h);
        }
    });
}

void AsyncExecutor::step(Handle h, Debugger::Command cmd) {
    post([this, h, cmd] {
        if (auto t = exec_.task(h)) {
            debugger_->command(*t, cmd);
            exec_.resume(h);
        }
    });
}

void AsyncExecutor::abort(Handle h) {
    post([this, h] { exec_.abort(h); });         // slices are short, so the worker sees this soon
}

void AsyncExecutor::abortAll() {
    post([this] { exec_.abortAll(); });
}

void AsyncExecutor::setScriptProfile(std::shared_ptr<ScriptProfile> profile) {
    post([this, profile = std::move(profile)] { exec_.instance().setScriptProfile(profile); });
}

void AsyncExecutor::setSerial(bool on) {
    post([this, on] { exec_.setSerial(on); });
}

void AsyncExecutor::setStepDelay(int ms) {
    delayMs_ = std::max(0, ms);
    cv_.notify_all();
}

bool AsyncExecutor::inspect(const std::function<void(Executor&)>& fn) {
    auto promise = std::make_shared<std::promise<void>>();
    auto future = promise->get_future();
    {
        std::lock_guard lk(mu_);
        if (stop_) return false;
        cmds_.push_back([this, &fn, promise] {
            fn(exec_);
            promise->set_value();
        });
        notifyWorker();
    }
    try {
        future.get();
    } catch (const std::future_error&) {      // the worker stopped before it got to this request
        return false;
    }
    return true;
}

ReloadReport AsyncExecutor::reload(std::shared_ptr<const Program> program) {
    ReloadReport r;
    if (!inspect([&](Executor& e) { r = e.reload(program); })) r.error = "the executor has stopped";
    return r;
}

bool AsyncExecutor::waitIdle(int timeoutMs) {
    std::unique_lock lk(mu_);
    auto done = [this] { return idle_.load() || stop_; };
    if (timeoutMs < 0) {
        idleCv_.wait(lk, done);
        return true;
    }
    return idleCv_.wait_for(lk, std::chrono::milliseconds(timeoutMs), done);
}

void AsyncExecutor::stop() {
    {
        std::lock_guard lk(mu_);
        if (stop_) return;
        stop_ = true;
        exec_.instance().requestAbort();
        notifyWorker();
    }
    if (thread_.joinable()) thread_.join();
    idleCv_.notify_all();
}

void AsyncExecutor::run() {
    auto last = Clock::now();
    bool runnable = false;
    double nextWake = -1;
    for (;;) {
        std::deque<std::function<void()>> batch;
        {
            std::unique_lock lk(mu_);
            auto wake = [this] { return stop_ || !cmds_.empty(); };
            if (!stop_ && cmds_.empty()) {
                int delay = delayMs_.load();
                if (runnable) {
                    if (delay > 0) cv_.wait_for(lk, std::chrono::milliseconds(delay), wake);      // slow motion, interruptible
                } else {
                    const auto timerWake = nextEventTimer();
                    auto deadline = timerWake;
                    if (nextWake >= 0) {
                        const auto taskWake = Clock::now() + std::chrono::duration_cast<Clock::duration>(
                            std::chrono::duration<double>(std::max(0.0005, nextWake)));
                        if (!deadline || taskWake < *deadline) deadline = taskWake;
                    }
                    if (!deadline) cv_.wait(lk, wake);
                    else if (*deadline > Clock::now()) {
                        bool usedNativeWait = false;
#ifdef _WIN32
                        if (deadline == timerWake) {
                            if (!timerWait_) timerWait_ = std::make_unique<TimerWait>();
                            usedNativeWait = timerWait_->waitUntil(lk, *deadline);
                        }
#endif
                        if (!usedNativeWait) cv_.wait_until(lk, *deadline, wake);
                    }
                }
            }
            if (stop_) break;
            batch.swap(cmds_);
        }
        for (auto& c : batch) c();

        const auto now = Clock::now();
        dispatchEventTimers(now);
        double dt = std::chrono::duration<double>(now - last).count();
        last = now;
        auto stats = exec_.pump(dt, delayMs_.load() > 0 ? 1 : 2000);
        runnable = stats.runnable || stats.ran > 0;
        nextWake = stats.nextWake;
        bool idleNow;
        {
            std::lock_guard lk(mu_);
            idleNow = cmds_.empty() && exec_.idle();
            idle_ = idleNow;
        }
        if (idleNow) idleCv_.notify_all();
    }
    {   // requests that were never started: dropping them releases callers that wait for an inspect()
        std::lock_guard lk(mu_);
        cmds_.clear();
    }
    // shutdown: end every task so that completion handlers see them
    exec_.abortAll();
    exec_.instance().clearAbort();
    exec_.pump(0, 1);
    idle_ = true;
    idleCv_.notify_all();
}

} // namespace fg
