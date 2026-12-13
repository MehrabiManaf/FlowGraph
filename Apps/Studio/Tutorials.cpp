// SPDX-License-Identifier: GPL-3.0-only
#include "Tutorials.hpp"

#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Animation.hpp>
#include <GLWidgets/Widgets/Application.hpp>
#include <GLWidgets/Widgets/Button.hpp>
#include <GLWidgets/Widgets/Docking.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/Settings.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <span>
#include <string>

namespace flowstudio {
namespace {
using glw::tr;
using Page = Tutorials::Page;

struct Step {
    Page page;
    const char* panel;
    const char* title;
    const char* text;
};

constexpr Step scriptSteps[]{
    {Page::Script, "graph", "Work in the graph",
     "An event such as Main starts execution. Right-click empty space to add a node, or drag from a pin to find compatible nodes."},
    {Page::Script, "myScript", "Organize your script",
     "Use the plus button in My Script to create variables and functions. Drag an item into the graph to use it."},
    {Page::Script, "details", "Edit a node",
     "Select a node to see its properties in Details. Unconnected input pins can take values directly on the node."},
    {Page::Script, "toolbar", "Run your script",
     "Use Run or press F5 to start your script. Watch the execution links light up and read messages in the Output Log."},
    {Page::Script, "debugger", "Pause and inspect",
     "Set a breakpoint on a node from its context menu. When execution pauses, the Debugger shows the call stack and current values."},
};

constexpr Step formSteps[]{
    {Page::Designer, "form-palette", "Build a form",
     "Drag controls from the Palette onto the form. Add a layout to group controls or to arrange them in rows and columns."},
    {Page::Designer, "form-inspector", "Navigate the layout",
     "Use the Inspector to select controls and layouts. Drag entries in the tree to rearrange them."},
    {Page::Designer, "form-details", "Set properties and events",
     "Select an item to edit its properties in Details. Use Edit Logic next to an event to open its handler."},
    {Page::FormLogic, "myScript", "Connect controls to Logic",
     "My Script lists the form's controls. Drag a control into the graph and connect it to the Target pin of a compatible node."},
    {Page::FormLogic, "graph", "Respond to events",
     "Start a graph with a form or control event. Connect its execution output to the nodes that should run when the event occurs."},
    {Page::Designer, "form-toolbar", "Preview and debug the form",
     "Press F5 or use Preview to run the form. Set a breakpoint in Logic to inspect its execution during Preview."},
};

std::span<const Step> steps(bool form) { return form ? std::span<const Step>(formSteps) : std::span<const Step>(scriptSteps); }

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

class Card final : public glw::Widget {
public:
    Card(const Step& step, std::size_t index, std::size_t count, std::function<void(int)> advance,
         std::function<void()> skip) {
        setPadding(glw::Insets::all(16));
        setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical, 9.0f));
        add(std::make_unique<glw::Label>(glw::Label::Props{
            .text = tr("Step {current} of {total}").arg("current", index + 1).arg("total", count), .fontSize = 12, .muted = true
        }));
        add(std::make_unique<glw::Label>(glw::Label::Props{.text = tr(step.title), .fontSize = 19, .wrap = true}));
        add(std::make_unique<glw::Label>(glw::Label::Props{.text = tr(step.text), .wrap = true}));
        auto row = std::make_unique<glw::Widget>();
        row->setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Horizontal, 6.0f));
        row->add(std::make_unique<glw::Button>(tr("Skip"), std::move(skip)));
        row->add(std::make_unique<glw::Widget>()).setStretch(1);
        auto& back = row->add(std::make_unique<glw::Button>(tr("Back"), [advance] { advance(-1); }));
        back.setEnabled(index > 0);
        next_ = &row->add(std::make_unique<glw::Button>(index + 1 == count ? tr("Finish") : tr("Next"),
                                                      [advance] { advance(1); }));
        add(std::move(row));
    }

    void focusNext() { next_->focus(); }

private:
    void onStyleChanged() override {
        if (const auto* ui = context()) {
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

    glw::Button* next_ = nullptr;
};

class Overlay final : public glw::Widget {
public:
    Overlay(std::unique_ptr<Card> card, std::function<void()> pause)
        : card_(&add(std::move(card))), pause_(std::move(pause)) {
        setHitTestVisible(false);
    }

    std::weak_ptr<int> lifetime() const { return lifetime_; }
    void focusNext() { card_->focusNext(); }

    void place(const glw::Widget* anchor) {
        const auto hostSize = parent()->size();
        const glw::Rect hostBounds{0, 0, hostSize.width, hostSize.height};
        glw::Rect target;
        if (anchor && anchor->root() == root() && anchor->visibleInTree()) {
            const auto p = parent()->mapFromRoot(anchor->mapToRoot({}));
            target = glw::Rect{p.x, p.y, anchor->size().width, anchor->size().height}.inflated(3).intersected(hostBounds);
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
        const float width = std::min(350.f, inner.width);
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
        p.strokeRoundedRect(t, 5, 2, context.ui.theme.palette.accent);
    }

    void onKey(glw::KeyEvent& event) override {
        if (event.pressed && event.key == glw::platform::Key::Escape) {
            event.handled = true;
            pause_();
        }
    }

    Card* card_;
    std::function<void()> pause_;
    glw::Rect target_;
    std::shared_ptr<int> lifetime_ = std::make_shared<int>(0);
    bool placed_ = false;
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
            begin(form, std::min(static_cast<std::size_t>(std::max(0, saved)), steps(form).size() - 1));
        });
    }

    void restart(bool form) {
        app_.post([this, life = std::weak_ptr(lifetime_), form] { if (!life.expired()) begin(form, 0); });
    }

    void close() {
        active_ = false;
        tick_.stop();
        removeOverlay();
    }

private:
    static std::string settingKey(bool form, const char* field) { return std::string(form ? "form." : "script.") + field; }

    void save() {
        settings_.setNumber(settingKey(form_, "step"), static_cast<double>(index_));
        if (!settings_.path().empty()) settings_.save();
    }

    void begin(bool form, std::size_t index) {
        close();
        form_ = form;
        index_ = index;
        active_ = true;
        show();
    }

    void show() {
        removeOverlay();
        const auto lesson = steps(form_);
        const auto& step = lesson[index_];
        const auto where = locate_(step.page, step.panel, true);
        auto* host = where.workspace ? dynamic_cast<TutorialHost*>(where.workspace->parent()) : nullptr;
        if (!host || !host->root()) { close(); return; }
        save();
        const auto life = std::weak_ptr(lifetime_);
        auto card = std::make_unique<Card>(step, index_, lesson.size(), [this, life](int direction) {
            app_.post([this, life, direction] {
                if (life.expired() || !active_) return;
                if (direction > 0 && index_ + 1 == steps(form_).size()) finish();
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
        overlay_->place(where.anchor);
        overlay_->focusNext();
        if (auto* clock = host->root()->context().scheduler) {
            tick_.start(*clock, std::chrono::milliseconds(70), [this] { refresh(); }, true);
        }
    }

    void refresh() {
        const auto& step = steps(form_)[index_];
        const auto where = locate_(step.page, step.panel, false);
        if (overlayLife_.expired() || !where.workspace || where.workspace->parent() != overlay_->parent()) {
            close();
            return;
        }
        if (overlay_->parent()->children().back().get() != overlay_)
            overlay_->parent()->setChildIndex(*overlay_, overlay_->parent()->children().size() - 1);
        overlay_->place(where.anchor);
    }

    void removeOverlay() {
        if (!overlayLife_.expired()) overlay_->parent()->removeChild(*overlay_);
        overlay_ = nullptr;
        overlayLife_.reset();
    }

    void finish() {
        settings_.setBoolean(settingKey(form_, "finished"), true);
        save();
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
    bool form_ = false;
    bool active_ = false;
};

Tutorials::Tutorials(glw::Application& app, Locate locate) : impl_(std::make_unique<Impl>(app, std::move(locate))) {}
Tutorials::~Tutorials() = default;
std::unique_ptr<glw::Widget> Tutorials::wrap(std::unique_ptr<glw::Widget> workspace) {
    return std::make_unique<TutorialHost>(std::move(workspace));
}
void Tutorials::offer(bool form) { impl_->offer(form); }
void Tutorials::restart(bool form) { impl_->restart(form); }
void Tutorials::close() { impl_->close(); }

}
