// SPDX-License-Identifier: GPL-3.0-only
#include "Tutorials.hpp"
#include "TutorialDemo.hpp"

#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Animation.hpp>
#include <GLWidgets/Widgets/Application.hpp>
#include <GLWidgets/Widgets/Button.hpp>
#include <GLWidgets/Widgets/CollapsiblePanel.hpp>
#include <GLWidgets/Widgets/Docking.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/ScrollArea.hpp>
#include <GLWidgets/Widgets/Settings.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <optional>
#include <span>
#include <string>

namespace flowstudio {
namespace {
using glw::tr;
using Page = Tutorials::Page;

using Step = Tutorials::Step;
using Demo = Tutorials::Demo;

Step panelStep(Page page, const char* panel, glw::LocalizedText name) {
    return {page, panel, tr("Arrange your panels"),
        tr("Use View > Panels to show or hide panels. If the tab is hidden, click the small handle on the top edge of the panel. Drag the tab to a docking guide and release."),
        {Demo::Panels, std::move(name)}};
}

const Step scriptSteps[]{
    {Page::Script, "graph", tr("Work in the graph"),
     tr("An event such as Main starts execution. Right-click empty space to add a node, or drag from a pin to find compatible nodes."),
     {Demo::Search, tr("Right-click"), "Print String"}},
    {Page::Script, "myScript", tr("Organize your script"),
     tr("Use the plus button in My Script to create variables and functions. Drag an item into the graph to use it."),
     {Demo::Add, tr("Variables"), "Score"}},
    {Page::Script, "details", tr("Edit a node"),
     tr("Select a node to see its properties in Details. Unconnected input pins can take values directly on the node."),
     {Demo::Edit, "String", "Hello!"}},
    {Page::Script, "toolbar", tr("Run your script"),
     tr("Use Run or press F5 to start your script. Watch the execution links light up and read messages in the Output Log."),
     {Demo::Key, tr("Run the script"), "F5"}},
    {Page::Script, "debugger", tr("Pause and inspect"),
     tr("Set a breakpoint on a node from its context menu. When execution pauses, the Debugger shows the call stack and current values."),
     {Demo::Key, "Print String", "F9"}},
    panelStep(Page::Script, "myScript", tr("My Script")),
};

const Step formSteps[]{
    {Page::Designer, "form-palette", tr("Build a form"),
     tr("Drag controls from the Palette onto the form. Add a layout to group controls or to arrange them in rows and columns."),
     {Demo::Drag, tr("Button"), tr("Form"), tr("Controls")}},
    {Page::Designer, "form-inspector", tr("Navigate the layout"),
     tr("Use the Inspector to select controls and layouts. Drag entries in the tree to rearrange them."),
     {Demo::Drag, tr("Button"), tr("Layout"), tr("Inspector")}},
    {Page::Designer, "form-details", tr("Set properties and events"),
     tr("Select an item to edit its properties in Details. Use Edit Logic next to an event to open its handler."),
     {Demo::Click, tr("Clicked"), tr("Edit Logic")}},
    {Page::FormLogic, "myScript", tr("Connect controls to Logic"),
     tr("My Script lists the form's controls. Drag a control into the graph and connect it to the Target pin of a compatible node."),
     {Demo::Wire, "Label", "Set Text", "Value", "Target"}},
    {Page::FormLogic, "graph", tr("Respond to events"),
     tr("Start a graph with a form or control event. Connect its execution output to the nodes that should run when the event occurs."),
     {Demo::Wire, "Clicked", "Print String"}},
    {Page::Designer, "form-toolbar", tr("Preview and debug the form"),
     tr("Press F5 or use Preview to run the form. Set a breakpoint in Logic to inspect its execution during Preview."),
     {Demo::Key, tr("Preview"), "F5"}},
    panelStep(Page::Designer, "form-palette", tr("Palette")),
};

std::span<const Step> introSteps(bool form) { return form ? std::span<const Step>(formSteps) : std::span<const Step>(scriptSteps); }

class TutorialHost final : public glw::Widget {
public:
    explicit TutorialHost(std::unique_ptr<glw::Widget> workspace) : workspace_(&add(std::move(workspace))) {}
    glw::Size leastSize() const override { return workspace_->leastSize(); }
    glw::Size greatestSize(glw::Size available) const override { return workspace_->greatestSize(available); }
    glw::Size sizeHint() const override { return workspace_->sizeHint(); }
    glw::SizePolicy horizontalSizePolicy() const override { return workspace_->horizontalSizePolicy(); }
    glw::SizePolicy verticalSizePolicy() const override { return workspace_->verticalSizePolicy(); }

private:
    glw::Size measureContent(glw::Size available) override { return workspace_->measure(available); }
    void arrangeContent(const glw::Rect& content) override { workspace_->arrange(content); }
    glw::Widget* workspace_;
};

// Keep navigation together at the trailing edge. In a narrow workspace start
// another line instead of squeezing buttons below their translated labels.
class TutorialActions final : public glw::Widget {
public:
    explicit TutorialActions(bool hasSkip) : hasSkip_(hasSkip) {
        setSizePolicy(glw::SizePolicy::Automatic, glw::SizePolicy::Fixed);
    }

    float singleRowWidth() { return rows(glw::unbounded, false).width; }

private:
    glw::Size measureContent(glw::Size available) override { return rows(available.width, false); }
    void arrangeContent(const glw::Rect& area) override { rows(area.width, true); }

    glw::Size rows(float width, bool arrange) {
        constexpr float gap = 6;
        glw::Size total{};
        for (std::size_t first = 0; first < children().size();) {
            float used = 0, height = 0;
            auto end = first;
            for (; end < children().size(); ++end) {
                const auto size = children()[end]->measure({glw::unbounded, glw::unbounded});
                if (end > first && used + gap + size.width > width) break;
                used += (end > first ? gap : 0) + size.width;
                height = std::max(height, size.height);
            }
            if (arrange) {
                float x = width - used;
                for (auto i = first; i < end; ++i) {
                    auto& button = *children()[i];
                    const float w = button.desiredSize().width;
                    const float start = hasSkip_ && i == 0 ? 0 : x;
                    button.arrange({rightToLeft() ? width - start - w : start, total.height, w, height});
                    x += w + gap;
                }
            }
            total.width = std::max(total.width, used);
            total.height += height + (end < children().size() ? gap : 0);
            first = end;
        }
        return total;
    }

    bool hasSkip_;
};

class Card final : public glw::Widget {
public:
    Card(const Step& step, std::size_t index, std::size_t count, bool waiting, std::function<void(int)> advance,
         std::function<void()> skip) {
        setPadding(glw::Insets::all(16));
        setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical, 9.0f));
        auto body = std::make_unique<glw::Widget>();
        body->setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical, 9.0f));
        if (index < count) {
            body->add(std::make_unique<glw::Label>(glw::Label::Props{
                .text = tr("Step {current} of {total}").arg("current", index + 1).arg("total", count), .fontSize = 12, .muted = true
            }));
        }
        body->add(std::make_unique<glw::Label>(glw::Label::Props{.text = step.title, .fontSize = 19, .wrap = true}));
        body->add(std::make_unique<glw::Label>(glw::Label::Props{.text = step.text, .wrap = true}));
        TutorialDemo* demo = nullptr;
        if (step.demo.kind != Demo::None) demo = &body->add(std::make_unique<TutorialDemo>(step.demo));
        auto& scroll = add(std::make_unique<glw::ScrollArea>());
        scroll.setStretch(1);
        scroll.setContent(std::move(body));
        auto row = std::make_unique<TutorialActions>(index < count);
        if (index < count) row->add(std::make_unique<glw::Button>(waiting ? tr("End Practice") : tr("Skip"), std::move(skip)));
        if (demo) {
            auto& replay = row->add(std::make_unique<glw::Button>(tr("Replay"), [demo] { demo->replay(); }));
            replay.setFocusable(false);
        }
        if (!waiting) {
            if (index < count) {
                auto& back = row->add(std::make_unique<glw::Button>(tr("Back"), [advance] { advance(-1); }));
                back.setEnabled(index > 0);
            }
            next_ = &row->add(std::make_unique<glw::Button>(index + 1 >= count ? tr("Finish") : tr("Next"),
                                                          [advance] { advance(1); }));
        }
        actions_ = &add(std::move(row));
    }

    void focusNext() { if (next_) next_->focus(); }
    float preferredWidth() {
        return std::max(350.f, actions_->singleRowWidth() + padding().horizontal());
    }

private:
    void onStyleChanged() override {
        if (const auto* ui = context(); ui && next_) {
            auto style = ui->theme.button;
            style.background.normal = ui->theme.palette.accent;
            style.text.normal = ui->theme.palette.onAccent;
            next_->setStyle(std::move(style));
        }
    }

    void paint(glw::PaintContext& context) override {
        const glw::Rect box{0, 0, size().width, size().height};
        const auto& palette = context.ui.theme.palette;
        context.painter.drawShadow(box, 9, 16, {0, 0, 0, 0.36f});
        context.painter.fillRoundedRect(box, 9, palette.layer);
        context.painter.strokeRoundedRect(box, 9, 1, palette.outline);
    }

    TutorialActions* actions_ = nullptr;
    glw::Button* next_ = nullptr;
};

// Use the label's untranslated identity. Details can rebuild its rows between
// ticks, so no pointer into the highlighted panel survives a refresh.
glw::Label* findLabel(glw::Widget& parent, const glw::LocalizedText& text) {
    for (auto& child : parent.children()) {
        auto* label = dynamic_cast<glw::Label*>(child.get());
        if (label && label->text() == text) return label;
        if (auto* found = findLabel(*child, text)) return found;
    }
    return nullptr;
}

class Overlay final : public glw::Widget {
public:
    Overlay(std::unique_ptr<Card> card, std::function<void()> pause)
        : card_(&add(std::move(card))), pause_(std::move(pause)) {
        setHitTestVisible(false);
    }

    std::weak_ptr<int> lifetime() const { return lifetime_; }
    void focusNext() { card_->focusNext(); }

    void place(glw::Widget* anchor, const Step& step) {
        const auto hostSize = parent()->size();
        const glw::Rect hostBounds{0, 0, hostSize.width, hostSize.height};
        glw::Rect target, row;
        if (anchor && anchor->root() == root() && anchor->visibleInTree()) {
            const auto p = parent()->mapFromRoot(anchor->mapToRoot({}));
            target = glw::Rect{p.x, p.y, anchor->size().width, anchor->size().height}.inflated(3).intersected(hostBounds);
            const auto& demo = step.demo;
            const std::string_view panel = step.panel;
            const bool member = panel == "myScript" && demo.kind == Demo::Drag;
            if (member || panel == "form-palette" || panel == "form-details" || demo.kind == Demo::Add) {
                if (auto* label = findLabel(*anchor, member ? demo.sourceDetail : demo.source)) {
                    if (!revealed_) {
                        for (auto* w = label->parent(); w && w != anchor; w = w->parent())
                            if (auto* section = dynamic_cast<glw::CollapsiblePanel*>(w))
                                section->setExpanded(true, false);
                        if (label->visibleInTree() && label->size().height > 0 && !target.empty()) {
                            label->scrollIntoView();
                            revealed_ = true;
                        }
                    }
                    if (label->visibleInTree()) {
                        const auto y = parent()->mapFromRoot(label->mapToRoot({})).y;
                        const float h = member ? label->parent()->size().height : label->size().height;
                        row = glw::Rect{target.x + 5, y - 3, target.width - 10, h + 6}.intersected(target);
                    }
                }
            }
        }
        if (row != row_) {
            row_ = row;
            invalidatePaint();
        }
        if (hostSize == size() && target == target_ && placed_) return;
        target_ = target;
        placed_ = true;
        if (hostSize != size()) arrange(hostBounds);
        else {
            arrangeCard(hostBounds);
            invalidatePaint();
        }
    }

private:
    void arrangeContent(const glw::Rect& content) override { arrangeCard(content); }

    void arrangeCard(const glw::Rect& room) {
        constexpr float margin = 12;
        const auto inner = room.inflated(-margin);
        if (inner.empty()) return;
        const float width = std::min(card_->preferredWidth(), inner.width);
        const float height = std::min(card_->measure({width, inner.height}).height, inner.height);
        const auto clamp = [&](glw::Rect r) {
            r.x = std::clamp(r.x, inner.x, inner.right() - width);
            r.y = std::clamp(r.y, inner.y, inner.bottom() - height);
            return r;
        };
        const float x = rightToLeft() ? inner.x : inner.right() - width;
        glw::Rect best{x, inner.bottom() - height, width, height};
        if (!target_.empty()) {
            const std::array candidates{
                glw::Rect{target_.right() + margin, target_.y, width, height},
                glw::Rect{target_.x - width - margin, target_.y, width, height},
                glw::Rect{target_.x, target_.bottom() + margin, width, height},
                glw::Rect{target_.x, target_.y - height - margin, width, height},
            };
            const auto overlap = [this](glw::Rect r) {
                const auto shared = r.intersected(target_);
                return shared.width * shared.height;
            };
            for (auto candidate : candidates) {
                candidate = clamp(candidate);
                if (overlap(candidate) <= overlap(best)) best = candidate;
                if (overlap(candidate) == 0) break;
            }
        }
        card_->arrange(best);
    }

    void paint(glw::PaintContext& context) override {
        if (target_.empty()) return;
        const auto [width, height] = size();
        const auto& t = target_;
        auto& p = context.painter;
        const glw::Color shade{0.06f, 0.08f, 0.11f, 0.21f};
        p.fillRect({0, 0, width, t.y}, shade);
        p.fillRect({0, t.bottom(), width, height - t.bottom()}, shade);
        p.fillRect({0, t.y, t.x, t.height}, shade);
        p.fillRect({t.right(), t.y, width - t.right(), t.height}, shade);
        const auto accent = context.ui.theme.palette.accent;
        if (row_.empty()) p.strokeRoundedRect(t, 5, 2, accent);
        else {
            p.fillRoundedRect(row_, 5, glw::withAlpha(accent, .10f));
            p.strokeRoundedRect(row_, 5, 1.5f, accent);
        }
    }

    void onKey(glw::KeyEvent& event) override {
        if (event.pressed && event.key == glw::platform::Key::Escape) {
            event.handled = true;
            pause_();
        }
    }

    Card* card_;
    std::function<void()> pause_;
    glw::Rect target_, row_;
    std::shared_ptr<int> lifetime_ = std::make_shared<int>(0);
    bool placed_ = false;
    bool revealed_ = false;
};

}

class Tutorials::Impl {
public:
    Impl(glw::Application& app, Locate locate) : app_(app), locate_(std::move(locate)) {
        const auto dir = app.platform().preferencesFolder("FlowGraph", "FlowGraph Studio");
        if (!dir.empty()) {
            settings_.setPath(dir + "tutorials.json");
            settings_.load();
        }
    }

    ~Impl() { close(); }

    void offer(bool form) {
        app_.post([this, life = std::weak_ptr(lifetime_), form] {
            if (life.expired() || active_ || settings_.boolean(settingKey(form, "finished"))) return;
            const int saved = settings_.integer(settingKey(form, "step"));
            begin(introSteps(form), std::min(static_cast<std::size_t>(std::max(0, saved)), introSteps(form).size() - 1), form);
        });
    }

    void restart(bool form) {
        app_.post([this, life = std::weak_ptr(lifetime_), form] { if (!life.expired()) begin(introSteps(form), 0, form); });
    }

    void startSample(std::vector<PracticeStep> lesson) {
        close();
        if (lesson.empty()) return;
        practice_ = std::move(lesson);
        index_ = 0;
        active_ = true;
        show();
    }

    void close() {
        active_ = false;
        tick_.stop();
        removeOverlay();
        practice_.clear();
        introForm_.reset();
    }

private:
    static std::string settingKey(bool form, const char* field) { return std::string(form ? "form." : "script.") + field; }

    void save() {
        if (!introForm_) return;
        settings_.setNumber(settingKey(*introForm_, "step"), static_cast<double>(index_));
        if (!settings_.path().empty()) settings_.save();
    }

    void begin(std::span<const Step> lesson, std::size_t index, std::optional<bool> introForm) {
        close();
        lesson_ = lesson;
        introForm_ = introForm;
        index_ = index;
        active_ = true;
        show();
    }

    void show() {
        removeOverlay();
        if (!practice_.empty() && practice_[index_].enter) practice_[index_].enter();
        const auto& step = currentStep();
        const auto where = locate_(step.page, step.panel, true);
        auto* host = where.workspace ? dynamic_cast<TutorialHost*>(where.workspace->parent()) : nullptr;
        if (!host || !host->root()) { close(); return; }
        save();
        const auto life = std::weak_ptr(lifetime_);
        const bool waiting = !practice_.empty() && bool(practice_[index_].completed);
        const auto count = practice_.empty() ? lesson_.size() : practice_.size() - 1;
        auto card = std::make_unique<Card>(step, index_, count, waiting, [this, life](int direction) {
            app_.post([this, life, direction] {
                if (life.expired() || !active_) return;
                if (!practice_.empty()) { finish(); return; }
                if (direction > 0 && index_ + 1 == lesson_.size()) finish();
                else if (direction > 0 || index_ > 0) {
                    if (direction > 0) ++index_; else --index_;
                    show();
                }
            });
        }, [this, life] { app_.post([this, life] { if (!life.expired() && active_) finish(); }); });
        overlay_ = &host->add(std::make_unique<Overlay>(std::move(card), [this, life] {
            app_.post([this, life] { if (!life.expired()) close(); });
        }));
        overlayLife_ = overlay_->lifetime();
        overlay_->place(where.anchor, step);
        if (!waiting) overlay_->focusNext();
        if (auto* clock = host->root()->context().scheduler) {
            tick_.start(*clock, std::chrono::milliseconds(70), [this] { refresh(); }, true);
        }
    }

    void refresh() {
        const auto& step = currentStep();
        const auto where = locate_(step.page, step.panel, false);
        if (overlayLife_.expired() || !where.workspace || where.workspace->parent() != overlay_->parent()) {
            close();
            return;
        }
        if (overlay_->parent()->children().back().get() != overlay_)
            overlay_->parent()->setChildIndex(*overlay_, overlay_->parent()->children().size() - 1);
        overlay_->place(where.anchor, step);
        if (practice_.empty() || !practice_[index_].completed) return;
        for (std::size_t i = 0; i < index_; ++i) {
            if (!practice_[i].requiredLater || practice_[i].completed()) continue;
            index_ = i;
            show();
            return;
        }
        if (practice_[index_].completed()) {
            ++index_;
            // Creating a function already inserts Return, and dragging from
            // a pin can connect it. Don't flash a new card for work already done.
            while (index_ + 1 < practice_.size() && practice_[index_].requiredLater &&
                   practice_[index_].completed && practice_[index_].completed()) ++index_;
            show();
        }
    }

    const Step& currentStep() const { return practice_.empty() ? lesson_[index_] : practice_[index_].view; }

    void removeOverlay() {
        if (!overlayLife_.expired()) overlay_->parent()->removeChild(*overlay_);
        overlay_ = nullptr;
        overlayLife_.reset();
    }

    void finish() {
        if (introForm_) {
            settings_.setBoolean(settingKey(*introForm_, "finished"), true);
            save();
        }
        close();
    }

    glw::Application& app_;
    Locate locate_;
    glw::Settings settings_;
    glw::Timer tick_;
    std::shared_ptr<int> lifetime_ = std::make_shared<int>(0);
    std::weak_ptr<int> overlayLife_;
    Overlay* overlay_ = nullptr;
    std::size_t index_ = 0;
    std::span<const Step> lesson_;
    std::vector<PracticeStep> practice_;
    std::optional<bool> introForm_;
    bool active_ = false;
};

Tutorials::Tutorials(glw::Application& app, Locate locate) : impl_(std::make_unique<Impl>(app, std::move(locate))) {}
Tutorials::~Tutorials() = default;
std::unique_ptr<glw::Widget> Tutorials::wrap(std::unique_ptr<glw::Widget> workspace) {
    return std::make_unique<TutorialHost>(std::move(workspace));
}
void Tutorials::offer(bool form) { impl_->offer(form); }
void Tutorials::restart(bool form) { impl_->restart(form); }
void Tutorials::startSample(std::vector<PracticeStep> lesson) { impl_->startSample(std::move(lesson)); }
void Tutorials::close() { impl_->close(); }

}
