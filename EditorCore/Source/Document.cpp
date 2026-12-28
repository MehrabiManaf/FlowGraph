// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <FlowGraphEditorCore/Document.hpp>

#include <FlowGraph/TypeExpr.hpp>

namespace fged::core {

namespace {
constexpr size_t kMaxUndo = 200;
constexpr auto kCoalesceTime = std::chrono::milliseconds(1500);
} // namespace

Document::Document(fg::Runtime& rt) : rt_(rt) { newScript(); }

void Document::markDirty(bool d) {
    if (dirty_ == d) return;
    dirty_ = d;
    titleChanged();
}

std::shared_ptr<const fg::TypeScope> Document::types() const {
    if (program_ && program_->types) return program_->types;
    return std::make_shared<fg::TypeScope>(rt_.registry());
}

StructNameProblem Document::structNameProblem(const std::string& name, const std::string& current) const {
    const fg::TypeExpr e = fg::TypeExpr::parse(name);
    if (name.empty() || !e.valid || !e.isPlain() || e.str() != name) return StructNameProblem::NotAName;
    if (name != current && script_.findStruct(name)) return StructNameProblem::StructExists;
    if (rt_.registry().findType(name)) return StructNameProblem::TypeExists;
    return StructNameProblem::None;
}

void Document::recompile() {
    if (beforeCompile_) beforeCompile_();
    program_ = fg::compile(script_, rt_.registry());
    if (!extensionError_.empty()) {
        program_->hasErrors = true;
        program_->diagnostics.push_back({fg::Diagnostic::Severity::Error, {}, 0, extensionError_});
    }
    compiled();
}

void Document::refresh() {
    recompile();
    changed(true);
}

// script_ holds a different script now: whatever belonged to the one before goes, and everybody hears of it.
void Document::replaced(const std::string& path, const std::string& title, std::string extensionError) {
    extensionError_ = std::move(extensionError);
    path_ = path;
    title_ = title;
    undo_.clear();
    redo_.clear();
    lastKey_.clear();
    debugger_.clearBreakpoints();
    scriptOpened();
    recompile();
    markDirty(false);
    scriptReplaced();
    changed(true);
    undoStateChanged();
    titleChanged();
}

void Document::newScript(const std::function<void(fg::Script&)>& init) {
    script_ = fg::Script();
    script_.name = "Untitled";
    if (init) init(script_);
    else script_.addEventGraph("EventGraph");
    fg::stampHostEvents(script_, registry());
    replaced({}, {});
}

void Document::setScript(const fg::Script& script, const std::string& title, std::string extensionError) {
    script_ = script;
    fg::stampHostEvents(script_, registry());
    replaced({}, title, std::move(extensionError));
}

bool Document::exportTo(const std::string& path, std::string* error) const {
    try {
        if (updateExtensions) {
            auto snapshot = script_;
            updateExtensions(snapshot);
            snapshot.save(path);
        } else script_.save(path);
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
    return true;
}

bool Document::load(const std::string& path, std::string* error, std::string extensionError) {
    try {
        auto script = fg::Script::load(path);
        if (extensionError.empty() && prepareExtensions) prepareExtensions(script);
        script_ = std::move(script);
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
    replaced(path, {}, std::move(extensionError));
    return true;
}

bool Document::save(const std::string& path, std::string* error) {
    const std::string target = path.empty() ? path_ : path;
    if (target.empty()) {
        if (error) *error = "no file name";
        return false;
    }
    try {
        if (updateExtensions) updateExtensions(script_);
        script_.save(target);
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
    path_ = target;
    markSaved();
    titleChanged();
    return true;
}

void Document::remember(const std::string& label, const std::string& key, std::function<void()> swapHost, bool script) {
    const auto now = std::chrono::steady_clock::now();
    const bool merge = !key.empty() && key == lastKey_ && now - lastEdit_ < kCoalesceTime && !undo_.empty()
        && bool(undo_.back().swapHost) == bool(swapHost) && undo_.back().script.empty() != script;
    if (!merge) {
        undo_.push_back({label, script ? script_.toText(0) : std::string{}, std::move(swapHost)});
        if (undo_.size() > kMaxUndo) undo_.erase(undo_.begin());
    }
    redo_.clear();
    lastKey_ = key;
    lastEdit_ = now;
}

void Document::recordHostEdit(const std::string& label, std::function<void()> swapState,
                              const std::string& key, const fg::Script* replacement) {
    remember(label, key, std::move(swapState), replacement != nullptr);
    markDirty(true);
    if (replacement) {
        script_ = *replacement;
        fg::stampHostEvents(script_, registry());
        refresh();
    }
    undoStateChanged();
}

void Document::edit(const std::string& label, const std::function<void(fg::Script&)>& fn, EditKind kind, const std::string& coalesceKey) {
    remember(label, coalesceKey, {}, true);
    fn(script_);
    fg::stampHostEvents(script_, registry());       // remember the signature of the host events the script handles
    markDirty(true);
    if (kind == EditKind::Structural) recompile();
    changed(kind == EditKind::Structural);
    undoStateChanged();
}

void Document::synchronizeHostEdit(const std::function<void(fg::Script&)>& fn) {
    const auto update = [&](std::vector<Step>& history) {
        for (auto& step : history) {
            auto& text = step.script;
            if (text.empty()) continue;
            auto snapshot = fg::Script::parse(text);
            fn(snapshot);
            text = snapshot.toText(0);
        }
    };
    update(undo_);
    update(redo_);
    lastKey_.clear();
    fn(script_);
    markDirty(true);
    recompile();
    changed(true);
    undoStateChanged();
}

void Document::restore(std::vector<Step>& from, std::vector<Step>& to) {
    if (from.empty()) return;
    auto& step = from.back();
    const bool replacedScript = !step.script.empty();
    if (replacedScript) {
        auto previous = fg::Script::parse(step.script);
        step.script = script_.toText(0);
        script_ = std::move(previous);
    }
    if (step.swapHost) step.swapHost();
    to.push_back(std::move(step));
    from.pop_back();
    lastKey_.clear();
    markDirty(true);
    recompile();
    if (replacedScript) scriptReplaced();
    changed(true);
    undoStateChanged();
}

void Document::undo() { restore(undo_, redo_); }
void Document::redo() { restore(redo_, undo_); }

const fg::CompiledGraph* Document::compiledGraph(const std::string& name) const {
    return program_ ? program_->findGraph(name) : nullptr;
}

std::vector<fg::Diagnostic> Document::diagnosticsFor(const std::string& graph, fg::NodeId node) const {
    std::vector<fg::Diagnostic> out;
    if (!program_) return out;
    for (auto& d : program_->diagnostics)
        if (d.graph == graph && d.node == node) out.push_back(d);
    return out;
}

} // namespace fged::core
