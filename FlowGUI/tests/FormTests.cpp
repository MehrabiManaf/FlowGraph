// SPDX-License-Identifier: GPL-3.0-only
#include "Form.hpp"
#include "ControlFont.hpp"
#include "InitialText.hpp"
#ifdef FLOWGUI_TEST_DESIGNER
#include "InitialTextEditor.hpp"
#endif
#include "DynamicControls.hpp"
#include "ItemRow.hpp"
#include "EmbeddedEvents.hpp"
#include "FormWindows.hpp"
#include <fstream>
#include "FormLayoutView.hpp"
#include "SlotFrame.hpp"
#include <FlowGraph/Intellisense.hpp>
#include <FlowGraph/Encoding.hpp>
#include <GLWidgets/Widgets/ProgressBar.hpp>
#include <GLWidgets/Widgets/Slider.hpp>
#include <GLWidgets/Widgets/ColorPicker.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/SearchField.hpp>
#include <GLWidgets/Widgets/ToolBar.hpp>
#include <GLWidgets/Widgets/StatusBar.hpp>
#include <GLWidgets/Widgets/RadioButton.hpp>
#include <GLWidgets/Widgets/ImageView.hpp>
#include <GLWidgets/Charts/BarChart.hpp>
#include <GLWidgets/Charts/LineChart.hpp>
#include <GLWidgets/Charts/Gauge.hpp>
#include <GLWidgets/Charts/Sparkline.hpp>
#include <GLWidgets/Charts/HeatMap.hpp>
#include <GLWidgets/Charts/HistogramChart.hpp>
#include <GLWidgets/Charts/ScatterChart.hpp>
#include <GLWidgets/Charts/PieChart.hpp>
#include <GLWidgets/Charts/TreeMap.hpp>
#include <GLWidgets/Text/Font.hpp>
#include <GLWidgets/Widgets/Canvas.hpp>
#include <GLWidgets/Text/GlyphAtlas.hpp>
#include <GLWidgets/Widgets/Button.hpp>
#include <GLWidgets/Widgets/CheckBox.hpp>
#include <GLWidgets/Widgets/ComboBox.hpp>
#include <GLWidgets/Widgets/CollapsiblePanel.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/LineEdit.hpp>
#include <GLWidgets/Widgets/MenuBar.hpp>
#include <GLWidgets/Widgets/ScrollArea.hpp>
#include <GLWidgets/Widgets/SpinBox.hpp>
#include <GLWidgets/Widgets/TableView.hpp>
#include <GLWidgets/Widgets/TextEdit.hpp>
#include <GLWidgets/Widgets/WindowFrame.hpp>
#include <GLWidgets/Widgets/ScrollArea.hpp>
#include <GLWidgets/Widgets/TreeView.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <iostream>
#include <mutex>

namespace {
void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

void checkTrackSizing() {
    using namespace flowgui;
    FormLayout model{.rows = 3, .columns = 2, .margins = {}, .rowWeights = {automaticWeight, 1, 3}, .columnWeights = {1, 3}, .spacing = 6};
    model.items = {
        {.id = "Fixed", .cell = {0, 0}, .placement = {.height = glw::SizePolicy::Fixed}},
        {.id = "Left", .cell = {1, 0}}, {.id = "Right", .cell = {1, 1}},
        {.id = "BottomLeft", .cell = {2, 0}}, {.id = "BottomRight", .cell = {2, 1}}
    };
    glw::Widget grid;
    buildLayout(grid, model, [](const FormItem& item) {
        auto widget = std::make_unique<glw::Widget>();
        widget->setMinimumSize({80, item.id == "Fixed" ? 25.0f : 40.0f});
        widget->setStretch(1);
        return widget;
    });
    const glw::Size room{806, 517};
    grid.measure(room);
    grid.arrange({0, 0, room.width, room.height});
    const auto& cells = grid.children();
    const auto close = [](float actual, float expected) { return std::abs(actual - expected) < 0.01f; };
    check(close(cells[0]->size().height, 25) && close(cells[1]->size().height, 25), "fixed row should fit its content, including empty cells");
    check(close(cells[2]->size().height, 120) && close(cells[4]->size().height, 360), "row heights must be in the configured ratio");
    check(close(cells[2]->size().width, 200) && close(cells[3]->size().width, 600), "column widths must be in the configured ratio");
    grid.arrange({0, 0, 206, room.height});
    check(close(cells[2]->size().width, 80) && close(cells[3]->size().width, 120),
          "a weighted column at its minimum must release the remaining space to other columns");

    model.columnWeights[0] = 0;
    model.rowWeights[2] = 0;
    glw::Widget fit;
    buildLayout(fit, model, [](const FormItem& item) {
        auto widget = std::make_unique<glw::Widget>();
        widget->setMinimumSize({80, item.id == "Fixed" ? 25.0f : 40.0f});
        widget->setStretch(1);
        return widget;
    });
    fit.measure(room);
    fit.arrange({0, 0, room.width, room.height});
    check(close(fit.children()[0]->size().width, 80) && close(fit.children()[4]->size().height, 40),
          "fit-to-content tracks must not receive extra room");

    FormLayout stack{.kind = LayoutKind::Horizontal, .margins = {}, .spacing = 6};
    stack.items = {{.placement = {.stretch = 1}}, {.placement = {.stretch = 3}}};
    glw::Widget row;
    buildLayout(row, stack, [](const FormItem&) {
        auto widget = std::make_unique<glw::Widget>();
        widget->setMinimumSize({20, 20});
        return widget;
    });
    row.measure({406, 100});
    row.arrange({0, 0, 406, 100});
    check(close(row.children()[0]->size().width, 100) && close(row.children()[1]->size().width, 300),
          "horizontal layouts must honor item stretch weights");

    stack.items[0].placement.width = glw::SizePolicy::Expanding;
    stack.items[0].placement.stretch = 0;
    glw::Widget fitRow;
    buildLayout(fitRow, stack, [](const FormItem&) {
        auto widget = std::make_unique<glw::Widget>();
        widget->setMinimumSize({20, 20});
        return widget;
    });
    fitRow.arrange({0, 0, 406, 100});
    check(close(fitRow.children()[0]->size().width, 20) && close(fitRow.children()[1]->size().width, 380),
          "an explicit fit-to-content slot must override a widget's automatic expansion");

    class WideItem final : public glw::Widget {
        glw::Size measureContent(glw::Size) override { return {400, 260}; }
    };
    FormLayout responsive{.rows = 1, .columns = 2, .margins = {}, .columnWeights = {1, 3}, .spacing = 6};
    responsive.items = {{.cell = {0, 0}}, {.cell = {0, 1}}};
    auto canvas = std::make_unique<glw::Widget>();
    auto* content = canvas.get();
    buildLayout(*canvas, responsive, [](const FormItem&) {
        auto widget = std::make_unique<WideItem>();
        widget->setMinimumSize({80, 30});
        return widget;
    });
    glw::ScrollArea viewport({.horizontal = glw::ScrollBarPolicy::Auto, .fitViewport = true});
    viewport.setContent(std::move(canvas));
    viewport.arrange({0, 0, 606, 100});
    check(close(viewport.maximumOffset().x, 0) && close(viewport.maximumOffset().y, 0) &&
            close(content->children()[0]->size().width, 150) && close(content->children()[1]->size().width, 450),
          "weighted grid should use the viewport when minimum sizes fit");
    viewport.arrange({0, 0, 110, 100});
    check(close(viewport.maximumOffset().x, 56) && close(content->children()[0]->size().width, 80) &&
            close(content->children()[1]->size().width, 80), "viewport should scroll if the minimum width cannot fit");
    viewport.arrange({0, 0, 606, 20});
    check(close(viewport.maximumOffset().y, 10), "viewport should scroll if the minimum height cannot fit");
}

class UiQueue {
public:
    flowgui::UiDispatch dispatcher() {
        return [this](std::function<void()> update) {
            {
                std::lock_guard lock(mutex_);
                updates_.push_back(std::move(update));
            }
            ready_.notify_one();
        };
    }

    void applyNext() {
        check(applyWithin(std::chrono::seconds(5)), "no update arrived from the script");
    }

    bool applyWithin(std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex_);
        if (!ready_.wait_for(lock, timeout, [this] { return !updates_.empty(); })) return false;
        auto update = std::move(updates_.front());
        updates_.pop_front();
        lock.unlock();
        update();
        return true;
    }

    bool empty() {
        std::lock_guard lock(mutex_);
        return updates_.empty();
    }

private:
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<std::function<void()>> updates_;
};

class FormTestRoot : public glw::UiHost {
public:
    glw::platform::WindowState windowState() const override { return glw::platform::WindowState::Normal; }
    void minimizeWindow() override {}
    void toggleMaximizeWindow() override {}
    void closeWindow() override {}
    void startTextInput() override {}
    void stopTextInput() override {}
    void setTextInputArea(const glw::Rect&) override {}
    std::string clipboardText() const override { return clipboard_; }
    void setClipboardText(const std::string& value) override { clipboard_ = value; styles_.reset(); }
    void setClipboardStyles(std::shared_ptr<const glw::TextClipboard> value) override { styles_ = std::move(value); }
    std::shared_ptr<const glw::TextClipboard> clipboardStyles() const override { return styles_; }
    glw::UiRoot* openPopup(glw::PopupRequest request) override {
        popup_.setContent(std::move(request.content));
        popup_.setSize(popup_.content()->measure({glw::unbounded, glw::unbounded}));
        popup_.layout();
        return &popup_;
    }
    glw::UiRoot& popup() { return popup_; }
    glw::UiRoot& root() { return root_; }
    void mount(std::unique_ptr<glw::Widget> view) { root_.setContent(std::move(view)); }

private:
    glw::text::FontLibrary fonts_;
    std::string clipboard_;
    std::shared_ptr<const glw::TextClipboard> styles_;
    glw::text::GlyphAtlas atlas_{0, 2048, 1};
    glw::Translator translator_;
    glw::UiContext context_{.fonts = fonts_, .atlas = atlas_, .translator = translator_,
                           .theme = glw::Theme::dark()};
    glw::UiRoot root_{context_, this}, popup_{context_};
};

void checkSlotSizing() {
    using namespace flowgui;
    auto form = Form::blank();
    FormLayout body{.kind = LayoutKind::Vertical, .panelExpanded = true};
    body.items.push_back({.id = "Pie", .content = Control{"PieChart"}});
    form.root.items.push_back({.id = "Panel", .title = "Share", .content = std::move(body)});
    form.root.items.push_back({.id = "Apply", .title = "Apply", .content = Control{"Button"}});
    auto& pie = form.find("Pie")->placement;
    pie.setMode(false, LayoutKind::Vertical, SlotMode::Fixed, 310);
    auto& button = form.find("Apply")->placement;
    button.setMode(true, LayoutKind::Vertical, SlotMode::Fill);
    button.heightLimits = {.minimum = 24, .maximum = 64};
    button.setMode(false, LayoutKind::Vertical, SlotMode::Fixed, 46);
    button.margin = {7, 4, 9, 2};
    form.save("Slots-roundtrip.flowui");
    const auto restored = Form::load("Slots-roundtrip.flowui", standardControls());
    const auto& slot = restored.find("Apply")->placement;
    check(slot.mode(false, LayoutKind::Vertical) == SlotMode::Fixed &&
          slot.mode(true, LayoutKind::Vertical) == SlotMode::Fill && slot.heightLimits.fixed == 46 &&
          slot.heightLimits.minimum == 24 && slot.heightLimits.maximum == 64 && slot.margin == button.margin,
          "slot dimensions or margins did not round-trip");
    UiQueue queue;
    FormTestRoot ui;
    auto view = makeFormView(restored, {}, {}, queue.dispatcher());
    auto& panel = dynamic_cast<glw::CollapsiblePanel&>(*view->children()[0]);
    const auto& chart = *panel.content().children().front()->children().front();
    const auto& apply = *view->children()[1];
    ui.mount(std::move(view));
    const auto paint = [&](glw::Size room) {
        ui.root().setSize(room);
        glw::paint::DrawList list;
        ui.root().paint(list);
    };
    paint({700, 600});
    check(chart.size().height == 310 && apply.size().height == 46, "fixed heights must reach the chart and button");
    const auto before = apply.bounds();
    panel.setExpanded(false, false);
    paint({700, 600});
    check(apply.bounds().y <= before.y - 310 && apply.size().height == 46, "collapsed panel should release the chart height");
    panel.setExpanded(true, false);
    paint({900, 700});
    check(chart.size().height == 310 && apply.bounds().y == before.y &&
          apply.size().width == before.width + 200 && apply.bounds().x == form.root.margins.start + 7,
          "Fill width should follow the form and fixed height should survive reopening");

    button.setMode(false, LayoutKind::Vertical, SlotMode::Fixed, 100);
    check(button.heightLimits.fixed == 64, "an explicit maximum must also bound a mouse resize");
    button.setMode(false, LayoutKind::Vertical, SlotMode::Automatic);
    check(button.heightLimits.fixed == 0 && button.heightLimits.minimum == 24 && button.margin.start == 7,
          "automatic sizing must only clear the fixed dimension");
    button.heightLimits.minimum = 80;
    form.save("Slots-invalid.flowui");
    bool rejected = false;
    try { Form::load("Slots-invalid.flowui", standardControls()); }
    catch (const std::runtime_error&) { rejected = true; }
    check(rejected, "conflicting minimum and maximum dimensions were accepted");

    FormLayout row{.kind = LayoutKind::Horizontal, .margins = {}, .spacing = 0};
    row.items.resize(3);
    for (auto& item : row.items) item.placement.setMode(true, row.kind, SlotMode::Fill, 1);
    row.items[0].placement.widthLimits.minimum = 180;
    row.items[1].placement.widthLimits.maximum = 60;
    glw::Widget stack;
    buildLayout(stack, row, [](const FormItem&) { return std::make_unique<glw::Widget>(); });
    stack.arrange({0, 0, 390, 80});
    check(stack.children()[0]->size().width == 180 && stack.children()[1]->size().width == 60 &&
          stack.children()[2]->size().width == 150, "unused width must pass to the remaining Fill items");
    stack.arrange({0, 0, 500, 80});
    check(stack.children()[0]->size().width == 220 && stack.children()[2]->size().width == 220,
          "a small maximum can release enough space for another item to grow beyond its minimum");
    row.setKind(LayoutKind::Vertical);
    const auto& turned = row.items.front().placement;
    check(turned.mode(true, row.kind) == SlotMode::Fill && turned.mode(false, row.kind) == SlotMode::Automatic,
          "switching stack direction must not turn a width weight into a height weight");

    FormLayout grid{.rows = 1, .columns = 1, .margins = {}, .rowWeights = {1}, .columnWeights = {1}};
    grid.items.push_back({.id = "Chart"});
    auto& cell = grid.items.front().placement;
    cell.horizontal = glw::Alignment::Center;
    cell.vertical = glw::Alignment::End;
    cell.margin = {5, 6, 5, 7};
    cell.setMode(true, grid.kind, SlotMode::Fixed, 140);
    cell.setMode(false, grid.kind, SlotMode::Fixed, 60);
    glw::Widget container;
    buildLayout(container, grid, [](const FormItem&) { return std::make_unique<glw::Widget>(); });
    container.arrange({0, 0, 400, 250});
    const auto& inside = *container.children()[0]->children()[0];
    check(inside.size() == glw::Size{140, 60} && inside.bounds().x == 130 && inside.bounds().y == 183,
          "a centered fixed item in a weighted grid cell must honor both alignment and outer margins");
}

void checkSlotDrag() {
    using namespace flowgui;
    namespace platform = glw::platform;
    int commits = 0, selections = 0;
    glw::Size last;
    FormTestRoot ui;
    auto stack = std::make_unique<glw::Widget>();
    FormLayout model{.kind = LayoutKind::Vertical, .margins = {}};
    model.items.push_back({.id = "Button"});
    model.items[0].placement.setMode(true, model.kind, SlotMode::Fill);
    model.items[0].placement.heightLimits.maximum = 84;
    SlotFrame* frame = nullptr;
    buildLayout(*stack, model, [&](const FormItem& item) {
        auto made = std::make_unique<SlotFrame>(std::make_unique<glw::Button>("Apply"), item.placement, model.kind,
            [&] { ++selections; frame->setSelected(true); }, glw::DragData{},
            [&](glw::Size size, bool commit) { last = size; if (commit) ++commits; });
        frame = made.get();
        return made;
    });
    ui.root().setSize({360, 250});
    ui.mount(std::move(stack));
    const auto paint = [&] { glw::paint::DrawList list; ui.root().paint(list); };
    const auto button = [&](bool down, glw::Point at) {
        ui.root().dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, down, 1, at});
    };
    const auto move = [&](glw::Point at) { ui.root().dispatch(platform::MouseMoved{1, at}); paint(); };
    paint();
    button(true, {80, 10});
    button(false, {80, 10});
    check(selections == 1, "clicking the control must select it");
    const auto initial = frame->size();
    const glw::Point edge{120, initial.height - 2};
    button(true, edge);
    move({120, 53});
    check(last == glw::Size{0, 55} && commits == 0 && frame->size() == glw::Size{initial.width, 55},
          "dragging the lower edge must preview only the height");
    button(false, {120, 53});
    check(commits == 1 && last.height == 55, "resizing must commit exactly once on release");
    button(true, {initial.width - 2, 53});
    move({198, 140});
    move({initial.width - 2, 53});
    button(false, {initial.width - 2, 53});
    check(commits == 1 && frame->size() == glw::Size{initial.width, 55},
          "dragging back to the origin must preserve flexible dimensions");
    button(true, {initial.width - 2, 53});
    move({198, 140});
    check(last == glw::Size{200, 84} && frame->size() == last, "corner resize must clamp both axes correctly");
    ui.root().dispatch(platform::KeyChanged{1, platform::Key::Escape, {}, true, false});
    button(false, {198, 140});
    paint();
    check(commits == 1 && last == glw::Size{} && frame->size() == glw::Size{initial.width, 55},
          "Escape must restore the previous geometry without saving");
}

void checkExitClosesTheFormSession(const char* node) {
    using namespace flowgui;
    auto form = Form::blank();
    form.root.items = {{.id = "Close", .title = "Close form", .content = Control{"Button"}}};
    auto& fn = form.logic.addFunction("Close Form");
    const auto entry = fn.nodes.front().id;
    auto& exit = fn.addNode(node);
    exit.defaults["Exit Code"] = 7;
    fn.connections = {{entry, "Then", exit.id, "In"}};

    auto& events = form.logic.addEventGraph();
    const auto clicked = events.addNode("event:Close.Clicked").id;
    auto& call = events.addNode("func.call");
    call.props["function"] = fn.name;
    const auto callId = call.id;
    const auto target = events.addNode("hostvar:Close").id;
    auto& set = events.addNode("m:FormButton.Set Text");
    set.defaults["Text"] = "Changed after Exit";
    events.connections = {{clicked, "Then", callId, "In"}, {callId, "Then", set.id, "In"},
                          {target, "Value", set.id, "Target"}};

    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> worker;
    std::vector<int> exitCodes;
    auto view = makeFormView(form, {}, {}, queue.dispatcher(), &worker, [&](int code) { exitCodes.push_back(code); });
    auto& button = dynamic_cast<glw::Button&>(*view->children().front());
    button.click();
    button.click();
    check(worker.lock()->waitIdle(5000), "Exit must finish the current event and abort the queued one");
    check(exitCodes.empty(), "Exit must notify the host on the form's UI thread");
    queue.applyNext();
    check(exitCodes == std::vector<int>{7} && queue.empty() && button.text().source == "Close form",
          "Exit inside a function must end the form session once, without continuing the caller");
}

void checkChildExitScope(bool application) {
    using namespace flowgui;
    auto project = std::make_shared<FormProject>(FormProject::blank());
    auto child = Form::blank();
    child.logic.name = "Child";
    child.root.items = {{.id = "Finish", .title = "Finish", .content = Control{"Button"}}};
    const auto id = project->add(child);
    auto& main = project->forms.at(project->startup);
    main.root.items = {{.id = "Child", .content = Control{"UserControl", fg::Json::object()}},
                       {.id = "Result", .title = "Waiting", .content = Control{"Button"}}};
    main.find("Child")->control()->properties.set("source", "form:" + id);
    auto& graph = project->logic.addEventGraph();
    const auto clicked = graph.addNode("event:" + formKey(id, "Finish.Clicked")).id;
    const auto finish = graph.addNode(application ? "form.exit" : "std.exit").id;
    const auto exited = graph.addNode("event:Child.Exited").id;
    const auto result = graph.addNode("hostvar:Result").id;
    auto& notify = graph.addNode("m:FormButton.Set Text");
    notify.defaults["Text"] = "Child closed";
    graph.connections = {{clicked, "Then", finish, "In"}, {exited, "Then", notify.id, "In"},
                         {result, "Value", notify.id, "Target"}};

    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> weak;
    auto view = makeProjectView(project, {}, {}, queue.dispatcher(), &weak);
    auto worker = weak.lock();
    auto& button = dynamic_cast<glw::Button&>(*view->children()[0]->children()[0]->children()[0]);
    auto& status = dynamic_cast<glw::Button&>(*view->children()[1]);
    button.click();
    queue.applyNext();
    check(worker->waitIdle(5000), "child exit must finish");
    if (application) {
        check(queue.empty() && status.text().source == "Waiting", "Exit must not run the local Exited handler");
        bool stopped = false;
        worker->inspect([&](fg::Executor& ex) { stopped = ex.instance().abortRequested(); });
        check(stopped, "Exit in an embedded form must stop the whole project");
    } else {
        queue.applyNext();
        check(status.text().source == "Child closed", "Close Form must let the parent handle Exited");
    }
}

void checkControlDashboard(const std::string& path) {
    using namespace flowgui;
    auto form = Form::load(path, standardControls());
    check(form.find("Refresh")->placement.columnSpan == 2 && form.root.itemAt({0, 1})->id == "Refresh",
          "a spanned cell must be occupied by its anchor item");
    check(!form.canAdd({.cell = {0, 1}}) && !form.canMove("Trend", {.cell = {0, 1}}),
          "a grid drop cannot overwrite a span");
    form.save("ControlDashboard-roundtrip.flowui");
    form = Form::load("ControlDashboard-roundtrip.flowui", standardControls());
    check(form.root.spacing == 12 && form.root.rowSizes == std::vector<float>{46} && form.find("Trend")->name == "Sales trend",
          "control name, spacing, and fixed row sizes must round-trip");

    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> target;
    auto view = makeFormView(form, path, {}, queue.dispatcher(), &target);
    view->measure({1000, 640});
    view->arrange({0, 0, 1000, 640});
    const auto& cells = view->children();
    check(std::abs(cells[0]->size().width - 990) < .01f && cells[1]->size().width == 0 &&
          cells[0]->size().height == 46 && cells[2]->bounds().y == 63, "grid must honor the span, fixed size, spacing, and margins");
    auto& button = dynamic_cast<glw::Button&>(*cells[0]->children().front());
    auto& trend = dynamic_cast<glw::LineChart&>(*cells[2]->children().front());
    auto& pie = dynamic_cast<glw::PieChart&>(*cells[3]->children().front());
    const auto executor = target.lock();
    check(bool(executor), "a form view must expose its executor to Designer");
    executor->postEvent("Form.Opened");
    for (int i = 0; i < 3; ++i) queue.applyNext();
    check(trend.series().size() == 2 && trend.series()[0]->data().x(4) == 5 && trend.series()[1]->data().y(2) == 18,
          "Set Named Series must replace each named series with its own XY data");
    check(pie.sliceCount() == 3 && pie.slice(1).id == "online" && pie.slice(1).value == 35,
          "Set Named Slices must preserve slice keys and update their values");
    check(button.text().source == "Reset chart view", "Logic did not update the button text");
    executor->postEvent("Breakdown.Slice Clicked", {"online", "Online", 35.0});
    queue.applyNext();
    check(button.text().source == "Online", "slice event did not expose its label to Logic");
    executor->postEvent("Trend.Point Clicked", {"target", "3, 18"});
    queue.applyNext();
    check(button.text().source == "target", "point event did not expose its series key to Logic");

    glw::PieSlice group{.label = "Group", .children = {{.label = "Leaf", .value = 5, .id = "leaf"}}, .id = "group"};
    const glw::PieSlice other{.label = "Other", .value = 7, .id = "other"};
    pie.setSlices({other, group});
    pie.setFocus({1});
    group.label = "Renamed";
    pie.setSlices({group, other});
    check(pie.focus() == std::vector<std::size_t>{0}, "renaming and reordering a slice must preserve its focused identity");
}

void checkSetSlice() {
    using namespace flowgui;
    auto form = Form::blank();
    auto properties = fg::Json::parse(R"({"slices":[{"id":"primary","label":"Cat1","value":2,"color":"#E08020"}]})");
    form.root.items = {{.id = "Pie", .content = Control{"PieChart", std::move(properties)}}};
    auto& graph = form.logic.addEventGraph();
    auto previous = graph.addNode("event:Form.Opened").id;
    const auto target = graph.addNode("hostvar:Pie").id;
    const auto set = [&](std::initializer_list<std::string> names, double value) {
        auto& slice = graph.addNode("m:FormPieChart.Set Slice");
        slice.props["levels"] = std::to_string(names.size());
        int level = 1;
        for (const auto& name : names) slice.defaults["Level " + std::to_string(level++)] = name;
        slice.defaults["Value"] = value;
        graph.connections.push_back({previous, "Then", slice.id, "In"});
        graph.connections.push_back({target, "Value", slice.id, "Target"});
        previous = slice.id;
    };
    set({"Cat1"}, 3);
    set({"primary"}, 5);
    set({"Cat1"}, 20);
    set({"Cat1", "Shared"}, 5);
    set({"Cat2", "Shared"}, 8);
    set({"Cat1", "Shared"}, 12);
    set({"Cat2", "Other", "Deep"}, 3);
    auto& legacy = graph.addNode("m:FormPieChart.Set Slice Value");
    legacy.defaults["Key"] = "Legacy";
    legacy.defaults["Value"] = 4.0;
    graph.connections.push_back({previous, "Then", legacy.id, "In"});
    graph.connections.push_back({target, "Value", legacy.id, "Target"});

    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> executor;
    auto view = makeFormView(form, {}, {}, queue.dispatcher(), &executor);
    auto& pie = dynamic_cast<glw::PieChart&>(*view->children().front());
    executor.lock()->postEvent("Form.Opened");
    check(executor.lock()->waitIdle(2000), "slice writes must not wait for the UI");
    queue.applyNext();
    check(pie.sliceCount() == 2 && pie.slice(0).id == "primary" && pie.slice(0).value == 20 && pie.slice(0).color,
          "Set Slice must update a root slice by name and keep its original identity and color");
    queue.applyNext(); // The legacy command is a separate operation.
    check(pie.sliceCount() == 3 && pie.slice(0).children.size() == 1 && pie.slice(0).children[0].value == 12 &&
          pie.slice(1).children.size() == 2 && pie.slice(1).children[0].value == 8 &&
          pie.slice(1).children[1].children.size() == 1 && pie.slice(1).children[1].children[0].value == 3 &&
          pie.slice(2).id == "Legacy" && pie.slice(2).value == 4,
          "Nested Set Slice paths must create parents and update same-named children independently");
}

void checkTreeMap() {
    using namespace flowgui;
    auto form = Form::blank();
    auto properties = fg::Json::parse(R"({"depth":3,"tiles":[{"id":"group","label":"Group"},{"id":"first","label":"Leaf","value":2,"parent":"group","color":"theme:1"}]})");
    form.root.items = {{.id = "Map", .title = "Breakdown", .content = Control{"TreeMap", std::move(properties)}}};
    auto& graph = form.logic.addEventGraph();
    const auto opened = graph.addNode("event:Form.Opened").id;
    const auto target = graph.addNode("hostvar:Map").id;
    const auto addValue = [&](const std::string& group, double value) {
        auto& tile = graph.addNode("m:FormTreeMap.Set Tile Value");
        tile.props["levels"] = "2";
        tile.defaults["Level 1"] = group;
        tile.defaults["Level 2"] = "Leaf";
        tile.defaults["Value"] = value;
        graph.connections.push_back({target, "Value", tile.id, "Target"});
        return tile.id;
    };
    const auto update = addValue("Group", 4);
    const auto insert = addValue("Second", 6);
    auto& named = graph.addNode("form.chart.set-named-tiles");
    named.inputs = {{"first", "float", false, false, 9.0}, {"Summary", "float", false, false, 3.0}};
    const auto batch = named.id;
    auto& focus = graph.addNode("m:FormTreeMap.Set Focus");
    focus.defaults["Key"] = "group";
    graph.connections.push_back({opened, "Then", update, "In"});
    graph.connections.push_back({update, "Then", insert, "In"});
    graph.connections.push_back({insert, "Then", batch, "In"});
    graph.connections.push_back({target, "Value", batch, "Target"});
    graph.connections.push_back({batch, "Then", focus.id, "In"});
    graph.connections.push_back({target, "Value", focus.id, "Target"});

    form.timers.push_back({.id = "Reload"});
    auto& reload = form.logic.addEventGraph("Replace tiles");
    const auto timeout = reload.addNode("event:Timer.Reload.Timeout").id;
    const auto map = reload.addNode("hostvar:Map").id;
    auto& columns = reload.addNode("fn:Charts.Tiles From Columns");
    const auto array = [](std::initializer_list<fg::Value> values) {
        auto data = std::make_shared<fg::ArrayData>();
        data->items = values;
        return fg::Value(std::move(data));
    };
    columns.defaults["Keys"] = array({"New", "group", "first"});
    columns.defaults["Values"] = array({7.0, 0.0, 10.0});
    columns.defaults["Parents"] = array({"", "", "group"});
    const auto tileList = columns.id;
    const auto replace = reload.addNode("m:FormTreeMap.Set Tiles").id;
    reload.connections = {{timeout, "Then", replace, "In"}, {map, "Value", replace, "Target"}, {tileList, "Tiles", replace, "Tiles"}};

    auto& erase = form.logic.addEventGraph("Remove branch");
    const auto click = erase.addNode("event:Map.Tile Clicked").id;
    const auto eraseTarget = erase.addNode("hostvar:Map").id;
    auto& remove = erase.addNode("m:FormTreeMap.Remove Tile");
    remove.defaults["Key"] = "group";
    erase.connections = {{click, "Then", remove.id, "In"}, {eraseTarget, "Value", remove.id, "Target"}};

    form.save("TreeMap.flowui");
    const auto restored = Form::load("TreeMap.flowui", standardControls());
    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> executor;
    auto view = makeFormView(restored, {}, {}, queue.dispatcher(), &executor);
    auto& tree = dynamic_cast<glw::TreeMap&>(*view->children().front());
    executor.lock()->postEvent("Form.Opened");
    check(executor.lock()->waitIdle(2000), "tile writes must not wait for the UI");
    for (int i = 0; i < 3; ++i) queue.applyNext();
    const auto& branches = tree.root().children;
    check(branches.size() == 3 && branches[0].children.size() == 1 && branches[0].children[0].value == 9 &&
          branches[0].children[0].color == tree.style().series[1] &&
          branches[1].children.size() == 1 && branches[1].children[0].value == 6 &&
          branches[2].label.source == "Summary" && branches[2].value == 3 &&
          tree.focus() == std::vector<std::size_t>{0},
          "TreeMap must preserve named nested tiles, add new roots, and focus by key");
    executor.lock()->postEvent("Timer.Reload.Timeout");
    queue.applyNext();
    check(tree.root().children.size() == 2 && tree.root().children[1].children[0].value == 10 &&
          tree.focus() == std::vector<std::size_t>{1}, "replacing the tiles must retain focus when a branch moves");
    executor.lock()->postEvent("Map.Tile Clicked", {"first", "first", 10.0, array({"group", "first"})});
    queue.applyNext();
    check(tree.root().children.size() == 1 && tree.root().children.front().label.source == "New" && tree.focus().empty(),
          "removing a TreeMap branch must remove its children and leave that branch's focus");

    fg::Runtime editor;
    auto& registry = editor.registry();
    registerFormNodes(registry);
    bindItem(registry, restored.root.items.front());
    registry.addFunction("Unrelated.Query", [](const fg::Value&) { return true; });
    const auto palette = fg::buildPalette({registry, &restored.logic, &restored.logic.graphs.front()});
    for (const auto* id : {"m:FormLineChart.Add Point", "fn:Charts.Make Point", "set:ChartPoint.X",
                           "fn:Charts.Make Slice", "fn:Charts.Tiles From Columns", "cast:TreeMapTile",
                           "fn:Charts.Theme Color", "m:FormLabel.Set Text Color", "get:PieSlice.Color"}) {
        const auto* old = registry.findNode(id);
        check(old && old->deprecation.since == "0.8.0" && !old->deprecation.replacement.empty() &&
              std::ranges::find(palette, id, &fg::NodeTemplate::defId) == palette.end(),
              "deprecated chart nodes must stay available to saved graphs only");
    }
    check(std::ranges::find(palette, "m:FormLineChart.Append Point", &fg::NodeTemplate::defId) != palette.end(),
          "the new Add Point must be available to authors");
    const auto fits = fg::filterPalette(registry, palette, {.type = registry.findType("FormTreeMap")});
    const auto has = [&](std::string_view id) { return std::ranges::find(fits, id, &fg::NodeTemplate::defId) != fits.end(); };
    check(has("m:FormTreeMap.Set Tile Value") && has("form.chart.set-named-tiles") && has("m:FormTreeMap.Set Tiles") &&
          has("m:FormControl.Set Visible") && has("util.print") &&
          !has("m:FormPieChart.Set Slice") && !has("m:FormLineChart.Set Values") && !has("fn:Unrelated.Query"),
          "TreeMap suggestions must contain compatible chart and control methods, without unrelated any nodes");
    const auto slice = std::ranges::find(palette, "m:FormPieChart.Set Slice", &fg::NodeTemplate::defId);
    check(slice != palette.end() && slice->title == "Set Slice Value" &&
          std::ranges::find(palette, "m:FormPieChart.Set Slice Value", &fg::NodeTemplate::defId) == palette.end(),
          "the renamed Pie node must keep its ID, with the older key-only node hidden");
    for (const auto* query : {"Make Slice", "Make Tile", "Slices From Columns", "Tiles From Columns"}) {
        const auto matches = fg::searchPaletteIndices(palette, query);
        const auto* expected = std::string_view(query).starts_with("Make") ? "fn:Charts.Make Chart Item" : "fn:Charts.Chart Items From Columns";
        check(std::ranges::any_of(matches, [&](auto i) { return palette[i].defId == expected; }),
              "search for the old chart builders must locate the shared builder");
    }
    const auto bar = std::ranges::find(palette, "m:FormBarChart.Add Category", &fg::NodeTemplate::defId);
    check(bar != palette.end() && bar->title == "Append Bar",
          "Append Bar must be discoverable and retain the original Add Category ID");
    check(registry.findNode("m:FormLineChart.Set Values") &&
          std::ranges::find(palette, "m:FormLineChart.Set Values", &fg::NodeTemplate::defId) == palette.end() &&
          std::ranges::find(palette, "m:FormLineChart.Set Series Values", &fg::NodeTemplate::defId) != palette.end(),
          "only one Line series values setter should be suggested, with the original node still resolvable");
    check(registry.findNode("form.chart.set-named-series")->customInputType == "array<any>" &&
          registry.canConnect(registry.findType("array<Point2D>"), registry.findType("array<any>")),
          "the default pin of Set Named Series must accept point arrays");
}

void checkLegacyChartPoints() {
    using namespace flowgui;
    auto old = Form::blank();
    old.root.items.push_back({.id = "Trend", .content = Control{"LineChart"}});
    old.logic.variables.push_back({"Saved", "array<ChartPoint>"});
    auto& graph = old.logic.addEventGraph();
    auto& click = graph.addNode("event:Trend.Point Clicked");
    click.props["sig"] = "(Series: string, X: float, Y: float)";
    const auto event = click.id;
    const auto chart = graph.addNode("hostvar:Trend").id;
    const auto make = graph.addNode("fn:Charts.Make Point").id;
    const auto read = graph.addNode("get:ChartPoint.X").id;
    const auto append = graph.addNode("m:FormLineChart.Add Point").id;
    auto& next = graph.addNode("m:FormLineChart.Add Point");
    next.defaults["X"] = 11.0;
    const auto second = next.id;
    graph.connections = {{event, "Then", append, "In"}, {chart, "Value", append, "Target"},
        {event, "X", make, "X"}, {make, "Point", read, "Target"}, {read, "X", append, "X"},
        {event, "Y", append, "Y"}, {append, "Then", second, "In"}, {chart, "Value", second, "Target"},
        {event, "Y", second, "Y"}};
    auto form = Form::fromJson(old.toJson(), standardControls());
    check(form.logic.variables.front().type == "array<Point2D>", "old point containers must migrate");
    const auto& g = form.logic.graphs.front();
    check(g.findNode(event)->prop("split.out.Point") == "1" && g.findNode(append)->def == "m:FormLineChart.Add Point" &&
          g.findNode(second)->defaults.at("X").toFloat() == 11, "legacy point inputs must keep their IDs and defaults");
    const auto saved = form.toJson();
    check(Form::fromJson(saved, standardControls()).toJson().dump() == saved.dump(), "reopening must not rewrite current pins");
    checkForm(form, {}, {});
    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> worker;
    auto view = makeFormView(form, {}, {}, queue.dispatcher(), &worker);
    worker.lock()->postEvent("Trend.Point Clicked", {"sample", "7, 9"});
    queue.applyNext();
    queue.applyNext();
    const auto& line = dynamic_cast<const glw::LineChart&>(*view->children().front());
    check(!line.series().empty() && line.series().front()->data().size() == 2, "the upgraded event must append both points");
    const auto& values = line.series().front()->data();
    check(values.x(0) == 7 && values.y(0) == 9 && values.x(1) == 11 && values.y(1) == 9,
          "click coordinates and defaults must reach the upgraded line chart");
}

void checkSharedChartItems() {
    using namespace flowgui;
    auto project = FormProject::blank();
    project.forms.at(project.startup).root.items = {
        {.id = "Pie", .content = Control{"PieChart"}},
        {.id = "Map", .content = Control{"TreeMap"}}
    };
    // Load a project that used both legacy types, including explicit generic arguments.
    project.logic.variables.push_back({"Saved", "array<TreeMapTile>"});
    auto& g = project.logic.addEventGraph();
    const auto opened = g.addNode("event:Form.Opened").id;
    const auto pie = g.addNode("hostvar:Pie").id;
    const auto map = g.addNode("hostvar:Map").id;
    auto& group = g.addNode("fn:Charts.Make Slice");
    group.defaults = {{"Key", "group"}, {"Label", "Albums"}};
    const auto parent = group.id;
    auto& child = g.addNode("fn:Charts.Make Tile");
    child.defaults = {{"Key", "leaf"}, {"Label", "Live"}, {"Parent", "group"}, {"Value", 42.0}, {"Color", "theme:1"}};
    const auto leaf = child.id;
    auto& array = g.addNode("array.make");
    array.props["count"] = "2";
    array.typeArgs["T"] = "PieSlice";
    const auto items = array.id;
    const auto fill = g.addNode("m:FormPieChart.Set Slices").id;
    const auto slices = g.addNode("m:FormPieChart.Get Slices").id;
    const auto copy = g.addNode("m:FormTreeMap.Set Tiles").id;
    const auto clear = g.addNode("m:FormPieChart.Clear Slices").id;
    const auto tiles = g.addNode("m:FormTreeMap.Get Tiles").id;
    const auto restore = g.addNode("m:FormPieChart.Set Slices").id;
    g.connections = {{opened, "Then", fill, "In"}, {pie, "Value", fill, "Target"},
        {parent, "Slice", items, "[0]"}, {leaf, "Tile", items, "[1]"}, {items, "Array", fill, "Slices"},
        {fill, "Then", slices, "In"}, {pie, "Value", slices, "Target"},
        {slices, "Then", copy, "In"}, {map, "Value", copy, "Target"}, {slices, "Result", copy, "Tiles"},
        {copy, "Then", clear, "In"}, {pie, "Value", clear, "Target"},
        {clear, "Then", tiles, "In"}, {map, "Value", tiles, "Target"},
        {tiles, "Then", restore, "In"}, {pie, "Value", restore, "Target"}, {tiles, "Result", restore, "Slices"}};
    project.save("SharedItems.flowui");
    const auto loaded = std::make_shared<FormProject>(FormProject::load("SharedItems.flowui", standardControls()));
    check(loaded->logic.variables.front().type == "array<ChartItem>" &&
          loaded->logic.graphs.front().findNode(items)->typeArgs.at("T") == "ChartItem",
          "project logic must migrate container declarations and explicit pin types");
    checkProject(*loaded, {}, {});
    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> worker;
    auto view = makeProjectView(loaded, {}, {}, queue.dispatcher(), &worker);
    worker.lock()->postEvent("Form.Opened");
    for (int i = 0; i < 6; ++i) queue.applyNext();
    const auto& chart = dynamic_cast<const glw::PieChart&>(*view->children()[0]);
    const auto& tree = dynamic_cast<const glw::TreeMap&>(*view->children()[1]);
    const auto& roots = tree.root().children;
    check(roots.size() == 1 && roots[0].label.source == "Albums" && roots[0].children.size() == 1 &&
          roots[0].children[0].value == 42 && roots[0].children[0].color == tree.style().series[1],
          "Get Slices must feed Set Tiles and retain the nested data after clearing the original pie");
    check(chart.sliceCount() == 1 && chart.slice(0).id == "group" && chart.slice(0).children.size() == 1 &&
          chart.slice(0).children[0].id == "leaf" && chart.slice(0).children[0].label.source == "Live" &&
          chart.slice(0).children[0].value == 42 && chart.slice(0).children[0].themeColorIndex == 1,
          "Get Tiles must restore pie keys, labels, hierarchy, values and theme color references");
}

void checkDialogs() {
    using namespace flowgui;
    fg::Runtime runtime;
    registerFormNodes(runtime.registry());
    for (const char* id : {"form.dialog.message", "form.dialog.question", "form.dialog.open", "form.dialog.open-many",
                           "form.dialog.save", "form.dialog.folder"})
        check(runtime.registry().findNode(id) && runtime.registry().findNode(id)->waits, "missing dialog node");

    fg::Script script;
    script.variables.push_back({"Result", "string", ""});
    auto& graph = script.addEventGraph();
    auto start = graph.addNode("event:Form.Opened").id;
    auto ask = graph.addNode("form.dialog.question").id;
    auto file = graph.addNode("form.dialog.folder").id;
    graph.connections = {{start, "Then", ask, "In"}, {ask, "Yes", file, "In"}};
    const auto record = [&](int source, const char* branch, const char* pin = nullptr) {
        auto& node = graph.addNode("var.set");
        node.props = {{"name", "Result"}, {"scope", "global"}};
        graph.connections.push_back({source, branch, node.id, "In"});
        if (pin) graph.connections.push_back({source, pin, node.id, "Value"});
        else node.defaults["Value"] = branch;
    };
    record(ask, "No");
    record(ask, "Cancelled");
    record(file, "Selected", "Path");
    record(file, "Cancelled");
    record(file, "Failed", "Error");
    auto program = runtime.compile(script);
    check(program->ok(), "failed to compile modal graph");
    FormBindings bindings;
    FormBindings::Answer answer;
    std::function<void(glw::platform::FileDialogResult)> choose;
    bindings.message = [&](auto, auto, bool question, auto callback) {
        check(question, "wrong modal dialog");
        answer = std::move(callback);
    };
    bindings.chooseFile = [&](auto request, auto callback) {
        check(request.kind == glw::platform::FileDialogKind::Folder, "wrong dialog kind");
        choose = std::move(callback);
    };
    const auto run = [&](std::optional<std::size_t> button, glw::platform::FileDialogResult files, const char* expected) {
        fg::Instance instance(program);
        instance.setUserData(&bindings);
        choose = {};
        auto task = instance.callEvent("Form.Opened").task;
        check(task && !task->done() && answer && !choose, "dialog must suspend before following any links");
        answer(button, {});
        instance.tick(0.02);
        if (button == 0) {
            check(!task->done() && choose, "yes should open a directory picker");
            choose(std::move(files));
            instance.tick(0.02);
        }
        check(task->done() && instance.getVariable("Result").toString() == expected, "incorrect modal result");
    };
    run({}, {}, "Cancelled");
    run(1, {}, "No");
    run(2, {}, "Cancelled");
    run(0, {.files = {"test folder"}}, "test folder");
    run(0, {}, "Cancelled");
    run(0, {.error = "Unavailable"}, "Unavailable");
}

void checkPanelAndTheme() {
    using namespace flowgui;
    auto form = Form::blank();
    check(!form.fixedSize, "new forms should be resizable");
    form.fixedSize = glw::Size{640, 425};
    form.colors = glw::ColorScheme::Midnight;
    form.style = glw::ThemeStyle::Fluid;
    FormLayout body{.kind = LayoutKind::Vertical, .panelExpanded = false};
    body.items.push_back({.id = "Field", .content = Control{"LineEdit", fg::Json::parse(R"({"echoMode":1})")}});
    form.root.items.push_back({.id = "Panel", .title = "Sign in", .content = std::move(body)});
    auto& graph = form.logic.addEventGraph();
    auto open = graph.addNode("event:Form.Opened").id;
    auto target = graph.addNode("hostvar:Panel").id;
    auto& expand = graph.addNode("m:FormCollapsiblePanel.Set Expanded");
    expand.defaults["Expanded"] = true;
    graph.connections = {{open, "Then", expand.id, "In"}, {target, "Value", expand.id, "Target"}};
    form.save("Panel-roundtrip.flowui");
    const auto restored = Form::load("Panel-roundtrip.flowui", standardControls());
    check(restored.colors == form.colors && restored.style == form.style, "lost form theme");
    check(restored.fixedSize == form.fixedSize, "lost fixed window dimensions");
    auto invalid = restored.toJson();
    invalid["fixedSize"].set("height", -1);
    bool rejected = false;
    try { Form::fromJson(invalid, standardControls()); } catch (const std::runtime_error&) { rejected = true; }
    check(rejected, "invalid fixed window dimensions accepted");
    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> worker;
    auto view = makeFormView(restored, {}, {}, queue.dispatcher(), &worker);
    auto& panel = dynamic_cast<glw::CollapsiblePanel&>(*view->children().front());
    auto& field = dynamic_cast<glw::LineEdit&>(*panel.content().children().front()->children().front());
    check(!panel.expanded() && field.echoMode() == glw::LineEdit::EchoMode::Password, "lost nested panel or echo mode");
    auto executor = worker.lock();
    bool unlimited = false;
    executor->inspect([&](fg::Executor& current) {
        const auto& limits = current.instance().limits();
        unlimited = !limits.maxTaskSeconds && !limits.maxContainerSize;
    });
    check(unlimited, "unexpected form task or collection limit");
    executor->postEvent("Form.Opened");
    check(executor->waitIdle(2000), "expand did not finish");
    queue.applyNext();
    check(panel.expanded(), "the graph did not expand the panel");
}

void checkBasicControls() {
    using namespace flowgui;
    auto form = Form::blank();
    form.root.items = {
        {.id = "Caption", .title = "Idle", .content = Control{"Label"}},
        {.id = "Input", .content = Control{"LineEdit", fg::Json::parse(R"({"text":"Initial","placeholder":"Write here"})")}},
        {.id = "Flag", .title = "Enabled", .content = Control{"CheckBox"}}
    };
    auto& graph = form.logic.addEventGraph();
    const auto open = graph.addNode("event:Form.Opened").id;
    const auto caption = graph.addNode("hostvar:Caption").id;
    const auto input = graph.addNode("hostvar:Input").id;
    const auto checkBox = graph.addNode("hostvar:Flag").id;
    auto& write = graph.addNode("m:FormLineEdit.Set Text");
    write.defaults["Text"] = "Updated\r\nin Logic";
    const auto textSetter = write.id;
    auto& flag = graph.addNode("m:FormCheckBox.Set Checked");
    flag.defaults["Checked"] = true;
    const auto flagSetter = flag.id;
    const auto text = graph.addNode("m:FormLineEdit.Get Text").id;
    const auto show = graph.addNode("m:FormLabel.Set Text").id;
    const auto toggle = graph.addNode("event:Flag.Toggled").id;
    const auto isChecked = graph.addNode("m:FormCheckBox.Is Checked").id;
    const auto enable = graph.addNode("m:FormLineEdit.Set Enabled").id;
    graph.connections = {
        {open, "Then", textSetter, "In"}, {input, "Value", textSetter, "Target"},
        {textSetter, "Then", flagSetter, "In"}, {checkBox, "Value", flagSetter, "Target"},
        {flagSetter, "Then", show, "In"}, {input, "Value", text, "Target"},
        {caption, "Value", show, "Target"}, {text, "Result", show, "Text"},
        {toggle, "Then", enable, "In"}, {input, "Value", enable, "Target"},
        {checkBox, "Value", isChecked, "Target"}, {isChecked, "Result", enable, "Enabled"}
    };
    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> executor;
    auto view = makeFormView(form, {}, {}, queue.dispatcher(), &executor);
    auto& label = dynamic_cast<glw::Label&>(*view->children()[0]);
    auto& field = dynamic_cast<glw::LineEdit&>(*view->children()[1]);
    auto& box = dynamic_cast<glw::CheckBox&>(*view->children()[2]);
    check(label.text().source == "Idle" && field.text() == "Initial" && !box.checked(), "controls must use their initial values");
    executor.lock()->postEvent("Form.Opened");
    check(executor.lock()->waitIdle(2000), "initial control Logic did not finish");
    for (int i = 0; i < 3; ++i) queue.applyNext();
    check(field.text() == "Updated in Logic", "Line Edit must apply Set Text");
    check(box.checked(), "Check Box must apply Set Checked");
    check(label.text().source == "Updated in Logic", "Logic getters must read the value queued by an earlier setter");
    box.toggle();
    queue.applyNext();
    check(!box.checked() && !field.enabled(), "the checkbox event must expose the latest selection to Logic");
}

void checkMenusAndDocks() {
    using namespace flowgui;
    Form form;
    form.root.rows = form.root.columns = 1;
    check(form.add({.id = "Menu", .content = Control{"MenuBar", fg::Json::parse(
        R"({"menus":[{"text":"&View","items":[{"kind":"submenu","text":"Panels","items":[{"id":"status","text":"Status","checkable":true}]}]}]})")}}, {}),
        "adding a menu bar to the form must succeed");
    check(form.titleBarMenu() == form.find("Menu"), "the first added menu bar must go in the title bar by default");
    auto multipleMenus = form;
    multipleMenus.root.setKind(LayoutKind::Vertical);
    check(multipleMenus.add({.id = "Inline", .content = Control{"MenuBar"}}, {.index = 0}) &&
          multipleMenus.titleBarMenu() == multipleMenus.find("Menu"),
          "a second added menu bar must leave the existing title-bar menu in place");
    auto inlineMenu = Form::blank();
    check(inlineMenu.add({.id = "Inline", .content = Control{"MenuBar", fg::Json::parse(R"({"titleBar":false})")}}, {}) &&
          !inlineMenu.titleBarMenu(), "an explicit inline placement must override the new menu bar default");
    FormItem panel{.id = "StatusDock", .title = "Status", .content = FormLayout{.kind = LayoutKind::Vertical},
                   .placement = {.visible = false}, .dock = DockPlacement{glw::DockSide::Bottom, 0.3f, false, true}};
    form.find("Menu")->control()->properties["menus"].items()[0]["items"].items()[0]["items"].items()[0].set("icon",
        fg::Json::parse(R"icon({"name":"status.svg","svg":"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 16 16'><rect width='16' height='16' fill='red'/></svg>"})icon"));
    check(form.add(std::move(panel), {.dockSide = glw::DockSide::Top}), "a dock must not need a free grid cell");
    check(form.find("StatusDock")->dock->side == glw::DockSide::Top, "dropping a dock must apply the chosen side");
    check(form.move("StatusDock", {.dockSide = glw::DockSide::Start}) &&
          form.move("StatusDock", {.dockSide = glw::DockSide::End}) &&
          form.move("StatusDock", {.dockSide = glw::DockSide::Bottom}),
          "a dock must be movable to each side of the same layout");
    check(form.add(FormItem{.id = "Status", .title = "Ready", .content = Control{"Label"}}, {.container = "StatusDock"}),
          "controls must be insertable into a dock widget");
    check(!form.canMove("StatusDock", {.container = "StatusDock"}), "a dock cannot move into its own layout");

    auto& graph = form.logic.addEventGraph();
    const auto dock = graph.addNode("hostvar:StatusDock").id;
    const auto caption = graph.addNode("hostvar:Status").id;
    const auto opened = graph.addNode("event:Form.Opened").id;
    const auto activate = graph.addNode("m:FormDockWidget.Activate").id;
    const auto triggered = graph.addNode("event:Menu.Action Triggered").id;
    const auto update = graph.addNode("m:FormLabel.Set Text").id;
    auto& hide = graph.addNode("m:FormControl.Set Visible");
    hide.defaults["Visible"] = false;
    graph.connections = {{opened, "Then", activate, "In"}, {dock, "Value", activate, "Target"},
                         {triggered, "Then", update, "In"}, {triggered, "Key", update, "Text"},
                         {caption, "Value", update, "Target"}, {update, "Then", hide.id, "In"},
                         {dock, "Value", hide.id, "Target"}};
    form.save("MenuAndDock.flowui");
    const auto restored = Form::load("MenuAndDock.flowui", standardControls());
    check(restored.titleBarMenu() == restored.find("Menu"), "the selected title-bar menu must survive saving");
    check(restored.root.items.size() == 1 && restored.root.docks.size() == 1 && restored.find("Status") &&
          restored.find("StatusDock")->dock->side == glw::DockSide::Bottom &&
          !restored.find("StatusDock")->dock->closable && !restored.find("StatusDock")->placement.visible &&
          restored.find("StatusDock")->dock->tabBarHidden,
          "dock placement and contents must survive saving independently of grid cells");

    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> worker;
    auto view = makeFormView(restored, {}, {}, queue.dispatcher(), &worker);
    auto& area = dynamic_cast<glw::DockArea&>(*view->children().front());
    auto& menu = dynamic_cast<glw::MenuBar&>(*area.center()->children().front()->children().front());
    check(!area.tabsOf("StatusDock"), "an initially hidden dock must leave the central layout free");
    worker.lock()->postEvent("Form.Opened");
    queue.applyNext();
    auto* tabs = area.tabsOf("StatusDock");
    check(tabs && tabs->tabBarHidden(), "Activate must show an initially hidden dock with the authored tab state");
    auto& label = dynamic_cast<glw::Label&>(*tabs->panelContent(*tabs->indexOf("StatusDock"))->children().front());
    const auto action = menu.menus().front().items.front().items.front().action;
    check(!action->icon().empty(), "a menu action must load its embedded SVG after saving");
    action->trigger();
    queue.applyNext();
    queue.applyNext();
    check(action->checked() && label.text().source == "status" && !area.tabsOf("StatusDock"),
          "menu actions must send their key to Logic and allow hiding a dock programmatically");
    worker.lock()->postEvent("Form.Opened");
    queue.applyNext();
    tabs = area.tabsOf("StatusDock");
    check(tabs && tabs->panelContent(*tabs->indexOf("StatusDock"))->children().front().get() == &label,
          "a reopened dock must preserve its live controls");
    auto edited = restored;
    const auto removed = edited.remove("StatusDock");
    check(removed && removed->controls == std::vector<std::string>{"Status"} && !edited.find("StatusDock"),
          "deleting a dock must remove its controls from the form model");
}

void checkDockableToolbar() {
    using namespace flowgui;
    auto form = Form::blank();
    form.root.items = {
        {.id = "Tools", .content = Control{"ToolBar", fg::Json::parse(R"({"docked":true,"side":"start","hideTab":false})")}},
        {.id = "Plain", .content = Control{"ToolBar"}}
    };
    form.save("Toolbar.flowui");
    const auto restored = Form::load("Toolbar.flowui", standardControls());
    check(toolbarSide(*restored.find("Tools")) == glw::DockSide::Start && !toolbarSide(*restored.find("Plain")),
          "the toolbar mode and initial side must survive saving");
    UiQueue queue;
    auto view = makeFormView(restored, {}, {}, queue.dispatcher());
    auto& area = dynamic_cast<FormDockArea&>(*view->children().front());
    auto* tabs = area.tabsOf("Tools");
    check(tabs && tabs->toolbarOnly() && !tabs->tabBarHidden() && !area.tabsOf("Plain"),
          "only a dockable toolbar should use a toolbar stack");
    auto& bar = dynamic_cast<FormToolBar&>(*tabs->panelContent(0));
    bar.setPanelVisible(false);
    check(!area.tabsOf("Tools"), "hiding a dockable toolbar should release its space");
    bar.setPanelVisible(true);
    check(area.tabsOf("Tools") && area.tabsOf("Tools")->panelContent(0) == &bar, "a toolbar must reopen with its actions");
}

void checkReusableTargets() {
    using namespace flowgui;
    Form form;
    form.root.rows = 1;
    form.root.items = {{.id = "First", .title = "1", .cell = {0, 0}, .content = Control{"Button"}},
                       {.id = "Second", .title = "2", .cell = {0, 1}, .content = Control{"Button"}}};
    auto& function = form.logic.addFunction("Update caption", {{"Button", "FormButton"}, {"Text", "string"}}, {});
    const auto entry = function.nodes.front().id;
    const auto leave = function.nodes.back().id;
    const auto write = function.addNode("m:FormButton.Set Text").id;
    auto& visibility = function.addNode("m:FormControl.Set Visible");
    visibility.defaults["Visible"] = false;
    function.connections = {{entry, "Then", write, "In"}, {entry, "Button", write, "Target"},
                            {entry, "Text", write, "Text"}, {write, "Then", visibility.id, "In"},
                            {entry, "Button", visibility.id, "Target"}, {visibility.id, "Then", leave, "In"}};
    for (const std::string id : {"First", "Second"}) {
        auto& graph = form.logic.addEventGraph(id);
        const auto event = graph.addNode("event:" + id + ".Clicked").id;
        const auto ref = graph.addNode(fg::Registry::hostVariablePrefix + id).id;
        auto& call = graph.addNode("func.call");
        call.props["function"] = "Update caption";
        call.defaults["Text"] = id + " updated";
        graph.connections = {{event, "Then", call.id, "In"}, {ref, "Value", call.id, "Button"}};
    }
    UiQueue queue;
    auto view = makeFormView(form, {}, {}, queue.dispatcher());
    auto& first = dynamic_cast<glw::Button&>(*view->children()[0]->children()[0]);
    auto& second = dynamic_cast<glw::Button&>(*view->children()[1]->children()[0]);
    first.click();
    queue.applyNext();
    queue.applyNext();
    check(first.text().source == "First updated" && second.text().source == "2" && !first.visible() && second.visible(),
          "the function or its inherited method updated the wrong Target");
    second.click();
    queue.applyNext();
    queue.applyNext();
    check(second.text().source == "Second updated" && !second.visible(), "the same function must accept a second control");

    fg::Runtime editor;
    auto& registry = editor.registry();
    registerFormNodes(registry);
    form.forEachItem([&](const FormItem& item) { bindItem(registry, item); });
    const auto* reference = registry.findNode("hostvar:First");
    check(reference && registry.hostVariables().size() == 2 && registry.renameHostVariable("First", "New name") &&
          registry.findNode("hostvar:First") == reference && reference->title == "New name", "renaming must preserve the reference");
    check(!registry.findNode("fn:First.Set Text")->userCreatable && registry.findNode("m:FormButton.Set Text")->userCreatable,
          "the palette should offer generic methods and keep old nodes available to existing forms");
    const auto retired = registry.takeHostVariable("First");
    check(retired.get() == reference && !registry.findNode("hostvar:First") && registry.hostVariables().size() == 1,
          "removing a control must withdraw the corresponding reference");
}

void checkDeletedTarget() {
    using namespace flowgui;
    auto form = Form::blank();
    check(form.root.kind == LayoutKind::Vertical && form.root.items.empty() && form.logic.graphs.empty(),
          "new forms should start with an empty vertical layout");
    check(form.root.spacing == 5.0f && form.root.margins == glw::Insets::all(5.0f),
          "new layouts must use 5 pixels of spacing and margins");
    checkForm(form, {}, {});
    form.root.items = {{.id = "Trigger", .content = Control{"Button"}},
                       {.id = "TargetButton", .content = Control{"Button"}}};
    auto& graph = form.logic.addEventGraph();
    const auto click = graph.addNode("event:Trigger.Clicked").id;
    const auto target = graph.addNode("hostvar:TargetButton").id;
    const auto update = graph.addNode("m:FormButton.Set Text").id;
    graph.connections = {{click, "Then", update, "In"}, {target, "Value", update, "Target"}};
    checkForm(form, {}, {});

    check(form.remove("TargetButton").has_value(), "could not remove the target button");
    form.save("DeletedTarget-roundtrip.flowui");
    const auto restored = Form::load("DeletedTarget-roundtrip.flowui", standardControls());
    check(restored.logic.toText() == form.logic.toText() && restored.logic.graphs.front().connections.size() == 2,
          "saving the form must preserve its broken reference and connections");

    fg::Runtime runtime;
    registerFormNodes(runtime.registry());
    restored.forEachItem([&](const FormItem& item) { bindItem(runtime.registry(), item); });
    const auto program = runtime.compile(restored.logic);
    const auto hasError = [&](fg::NodeId node, const std::string& input) {
        return std::ranges::any_of(program->diagnostics, [&](const fg::Diagnostic& diagnostic) {
            return diagnostic.severity == fg::Diagnostic::Severity::Error && diagnostic.node == node &&
                   diagnostic.message.find(input) != std::string::npos;
        });
    };
    check(!program->ok() && hasError(target, "Host reference 'TargetButton'") &&
          hasError(update, "Input 'Target' requires a connected object reference"),
          "the missing reference and the method that uses it must both report errors");
}

void checkAppendSinglePoint() {
    using namespace flowgui;
    auto form = Form::blank();
    form.root.items = {{.id = "Trend", .content = Control{"LineChart"}}};
    auto& graph = form.logic.addEventGraph();
    const auto opened = graph.addNode("event:Form.Opened").id;
    const auto target = graph.addNode("hostvar:Trend").id;
    auto& point = graph.addNode("fn:Graphics.Make Point");
    point.defaults = {{"X", 7.0}, {"Y", 42.0}};
    const auto pointId = point.id;
    fg::Runtime editor;
    registerFormNodes(editor.registry());
    const auto palette = fg::buildPalette({editor.registry(), &form.logic, &graph});
    const auto makeArray = std::ranges::find(palette, "array.make", &fg::NodeTemplate::defId);
    check(makeArray != palette.end(), "Make Array must be available in Logic");
    const auto points = fg::instantiate(graph, *makeArray, 0, 0).id;
    const auto append = graph.addNode("m:FormLineChart.Append Points").id;
    graph.connections = {{opened, "Then", append, "In"}, {target, "Value", append, "Target"},
                         {pointId, "Point", points, "[0]"}, {points, "Array", append, "Points"}};

    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> executor;
    auto view = makeFormView(form, {}, {}, queue.dispatcher(), &executor);
    executor.lock()->postEvent("Form.Opened");
    queue.applyNext();
    const auto& chart = dynamic_cast<glw::LineChart&>(*view->children().front());
    check(chart.series().size() == 1 && chart.series().front()->data().size() == 1 &&
          chart.series().front()->data().x(0) == 7 && chart.series().front()->data().y(0) == 42,
          "Append Points must append exactly the one point produced by Make Array");
}

void checkChartDecorationAndColors(bool legacy) {
    using namespace flowgui;
    auto form = Form::blank();
    form.root.items = {
        {.id = "Trend", .title = "Trend", .content = Control{"LineChart", fg::Json::parse(
            R"({"titleLocation":1,"titleAlignment":1,"legendLocation":3,"legendAlignment":2})")}},
        {.id = "Share", .title = "Share", .content = Control{"PieChart", fg::Json::parse(
            R"({"titleAlignment":2,"legendLocation":1,"legendAlignment":1})")}}
    };
    auto& graph = form.logic.addEventGraph();
    const auto opened = graph.addNode("event:Form.Opened").id;
    const auto trend = graph.addNode("hostvar:Trend").id;
    const auto share = graph.addNode("hostvar:Share").id;
    auto& palette = graph.addNode(legacy ? "fn:Charts.Theme Color" : "fn:Charts.Theme Color (Color)");
    palette.defaults["Index"] = fg::Value(12);
    const auto picked = palette.id;
    const auto random = graph.addNode(legacy ? "fn:Charts.Random Theme Color" : "fn:Charts.Random Theme Color (Color)").id;
    auto& slice = graph.addNode(legacy ? "fn:Charts.Make Slice" : "fn:Charts.Make Chart Item");
    slice.defaults = {{"Key", "online"}, {"Label", "Online"}, {"Value", 10.0}};
    const auto sliceId = slice.id;
    auto& slices = graph.addNode("array.make");
    slices.props["count"] = "1";
    const auto slicesId = slices.id;
    const auto setPie = graph.addNode("m:FormPieChart.Set Slices").id;
    const auto setLine = graph.addNode(legacy ? "m:FormLineChart.Set Series Color" : "m:FormLineChart.Set Series Color (Color)").id;
    graph.connections = {{opened, "Then", setPie, "In"}, {share, "Value", setPie, "Target"},
                         {picked, "Color", sliceId, "Color"}, {sliceId, legacy ? "Slice" : "Item", slicesId, "[0]"}, {slicesId, "Array", setPie, "Slices"},
                         {setPie, "Then", setLine, "In"}, {trend, "Value", setLine, "Target"}, {random, "Color", setLine, "Color"}};
    form.save("ChartDecoration-roundtrip.flowui");
    const auto restored = Form::load("ChartDecoration-roundtrip.flowui", standardControls());
    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> target;
    auto view = makeFormView(restored, {}, {}, queue.dispatcher(), &target);
    const auto executor = target.lock();
    check(bool(executor), "chart appearance test needs a live form executor");
    const glw::Color blue{0, 0, 1}, green{0, 1, 0};
    executor->inspect([&](fg::Executor& current) {
        auto palette = std::make_shared<FormBindings::ChartPalette>();
        palette->fill(blue);
        (*palette)[12 % palette->size()] = green;
        static_cast<FormBindings*>(current.instance().userData())->chartPalette.store(std::move(palette));
    });
    executor->postEvent("Form.Opened");
    queue.applyNext();
    queue.applyNext();

    const auto& line = dynamic_cast<const glw::LineChart&>(*view->children()[0]);
    const auto& pie = dynamic_cast<const glw::PieChart&>(*view->children()[1]);
    check(line.titleLocation() == glw::Chart::TitleLocation::Bottom && line.titleAlignment() == glw::Alignment::Center &&
          line.legendLocation() == glw::Chart::LegendLocation::End && line.legendAlignment() == glw::Alignment::End &&
          pie.titleLocation() == glw::Chart::TitleLocation::Top && pie.titleAlignment() == glw::Alignment::End &&
          pie.legendLocation() == glw::Chart::LegendLocation::Bottom && pie.legendAlignment() == glw::Alignment::Center,
          "chart decoration placement must round-trip and reach the live chart");
    check(pie.sliceCount() == 1 && pie.slice(0).color == green && !pie.slice(0).themeColorIndex,
          "Theme Color must return the RGB value from the wrapped palette index");
    check(line.series().size() == 1 && !line.series()[0]->props().themeColorIndex &&
          (line.series()[0]->props().color == blue || line.series()[0]->props().color == green),
          "Random Theme Color must return the RGB value of an entry from the current palette");
}

void checkChartGetters() {
    using namespace flowgui;
    auto form = Form::blank();
    form.root.items = {
        {.id = "Bars", .content = Control{"BarChart", fg::Json::parse(
            R"({"barLayout":1,"categories":["North"],"series":[{"id":"Sales","values":[2]}]})")}},
        {.id = "Pie", .content = Control{"PieChart", fg::Json::parse(
            R"({"slices":[{"id":"Branch","value":90},{"id":"Positive","parent":"Branch","value":3},{"id":"Negative","parent":"Branch","value":-2}]})")}},
        {.id = "Tiles", .content = Control{"TreeMap", fg::Json::parse(
            R"({"tiles":[{"id":"A","value":90},{"id":"Child","parent":"A","value":9}]})")}},
        {.id = "Line", .content = Control{"LineChart", fg::Json::parse(R"({"series":[{"id":"Series","values":[1,2,3]}]})")}},
        {.id = "PieCount", .content = Control{"Label"}},
        {.id = "BarValue", .content = Control{"Label"}},
        {.id = "TileValue", .content = Control{"Label"}},
        {.id = "PointCount", .content = Control{"Label"}},
        {.id = "EmptyBars", .content = Control{"BarChart"}}
    };
    auto& graph = form.logic.addEventGraph();
    const auto opened = graph.addNode("event:Form.Opened").id;
    const auto bar = graph.addNode("hostvar:Bars").id;
    const auto pie = graph.addNode("hostvar:Pie").id;
    const auto tiles = graph.addNode("hostvar:Tiles").id;
    const auto line = graph.addNode("hostvar:Line").id;
    const auto emptyBars = graph.addNode("hostvar:EmptyBars").id;

    auto& array = graph.addNode("array.make");
    array.props["count"] = "1";
    array.typeArgs["T"] = "int";
    array.defaults["[0]"] = 17;
    const auto values = array.id;
    auto& series = graph.addNode("m:FormBarChart.Set Series Values");
    series.defaults["Series"] = "Sales";
    const auto setBars = series.id;
    auto& slice = graph.addNode("m:FormPieChart.Set Slice");
    slice.defaults = {{"Level 1", "New"}, {"Value", 8.0}};
    const auto setPie = slice.id;
    auto& category = graph.addNode("m:FormBarChart.Add Category");
    category.defaults = {{"Category", "South"}, {"Value", 23.0}};
    const auto appendBar = category.id;
    auto& firstBar = graph.addNode("m:FormBarChart.Add Category");
    firstBar.defaults = {{"Category", "January"}, {"Value", 12.0}};
    const auto appendFirstBar = firstBar.id;
    auto& secondBar = graph.addNode("m:FormBarChart.Add Category");
    secondBar.defaults = {{"Category", "January"}, {"Value", 23.0}, {"Series", "Forecast"}};
    const auto appendSecondBar = secondBar.id;
    auto& editBar = graph.addNode("m:FormBarChart.Set Bar Value");
    editBar.defaults = {{"Category Index", 1}, {"Value", 41.0}};
    const auto changeBar = editBar.id;
    auto& addPoint = graph.addNode("m:FormLineChart.Append Point");
    addPoint.defaults = {{"Point", "3, 11"}};
    const auto newPoint = addPoint.id;
    auto& sliceColor = graph.addNode("m:FormPieChart.Set Slice Color");
    sliceColor.defaults = {{"Key", "New"}, {"Color", "#12ABEF"}};
    const auto recolor = sliceColor.id;
    graph.connections = {{opened, "Then", setBars, "In"}, {bar, "Value", setBars, "Target"},
                         {values, "Array", setBars, "Values"}, {setBars, "Then", appendBar, "In"}, {bar, "Value", appendBar, "Target"},
                         {appendBar, "Then", changeBar, "In"}, {bar, "Value", changeBar, "Target"},
                         {changeBar, "Then", newPoint, "In"}, {line, "Value", newPoint, "Target"},
                         {newPoint, "Then", setPie, "In"}, {pie, "Value", setPie, "Target"},
                         {setPie, "Then", recolor, "In"}, {pie, "Value", recolor, "Target"},
                         {recolor, "Then", appendFirstBar, "In"}, {emptyBars, "Value", appendFirstBar, "Target"},
                         {appendFirstBar, "Then", appendSecondBar, "In"}, {emptyBars, "Value", appendSecondBar, "Target"}};

    auto previous = appendSecondBar;
    const auto readIntoLabel = [&](const char* method, fg::NodeId target, const char* label,
                                   std::map<std::string, fg::Value> defaults = {}) {
        auto& getter = graph.addNode(method);
        for (auto& [key, value] : defaults) getter.defaults.emplace(key, std::move(value));
        const auto query = getter.id;
        const auto text = graph.addNode(std::string("hostvar:") + label).id;
        const auto update = graph.addNode("m:FormLabel.Set Text").id;
        graph.connections.insert(graph.connections.end(),
            {{previous, "Then", query, "In"}, {target, "Value", query, "Target"}, {query, "Then", update, "In"},
             {query, "Result", update, "Text"}, {text, "Value", update, "Target"}});
        previous = update;
    };
    readIntoLabel("m:FormPieChart.Get Slice Total", pie, "PieCount", {{"Key", "Branch"}});
    readIntoLabel("m:FormBarChart.Get Bar Value", bar, "BarValue", {{"Category Index", 1}});
    readIntoLabel("m:FormTreeMap.Get Tile Total", tiles, "TileValue", {{"Key", "A"}});
    readIntoLabel("m:FormLineChart.Get Point Count", line, "PointCount", {{"Series", "Series"}});

    form.save("ChartGetters-roundtrip.flowui");
    const auto restored = Form::load("ChartGetters-roundtrip.flowui", standardControls());
    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> worker;
    auto view = makeFormView(restored, {}, {}, queue.dispatcher(), &worker);
    const auto& bars = dynamic_cast<const glw::BarChart&>(*view->children()[0]);
    check(bars.layout() == glw::BarLayout::Stacked && bars.category(0).source == "North" && bars.value(0, 0) == 2,
          "the authored BarChart must retain its layout, categories and initial series values");
    worker.lock()->postEvent("Form.Opened");
    for (int i = 0; i < 16; ++i) queue.applyNext();
    check(bars.categoryCount() == 2 && bars.category(1).source == "South" && bars.value(0, 0) == 17,
          "adding a category must keep the earlier values and use the first series by default");
    const auto& appended = dynamic_cast<const glw::BarChart&>(*view->children()[8]);
    check(appended.categoryCount() == 2 && appended.seriesCount() == 2 &&
          appended.category(0).source == "January" && appended.category(1).source == "January" &&
          appended.value(0, 0) == 12 && appended.value(1, 0) == 0 &&
          appended.value(0, 1) == 0 && appended.value(1, 1) == 23,
          "Append Bar must create a default series, preserve earlier values and append even when the label repeats");
    const auto text = [&](std::size_t index) { return dynamic_cast<const glw::Label&>(*view->children()[index]).text().source; };
    const auto& slices = dynamic_cast<const glw::PieChart&>(*view->children()[1]);
    const auto& points = dynamic_cast<const glw::LineChart&>(*view->children()[3]).series().front()->data();
    check(slices.sliceCount() == 2 && slices.slice(1).id == "New" && slices.slice(1).color.has_value() &&
          points.x(3) == 3 && points.y(3) == 11, "Add Point and Set Slice Color must update the selected items");
    check(text(4) == "3.0" && text(5) == "41.0" && text(6) == "9.0" && text(7) == "4",
          "chart getter outputs must reflect the data, including mutations queued just before the read");
}

void checkFormTimers() {
    using namespace flowgui;
    using namespace std::chrono_literals;
    auto form = Form::blank();
    form.timers = {{.id = "Pulse", .name = "Refresh", .intervalMs = 100, .startOnOpen = true},
                   {.id = "Once", .intervalMs = 0, .repeat = false}};
    form.root.items = {{.id = "PulseStatus", .content = Control{"Label"}},
                       {.id = "OnceStatus", .content = Control{"Label"}},
                       {.id = "Stop", .content = Control{"Button"}}};
    const auto addTimeout = [&](const FormTimer& timer, const std::string& label) {
        auto& graph = form.logic.addEventGraph(timer.id);
        const auto timeout = graph.addNode("event:" + timer.event()).id;
        const auto target = graph.addNode("hostvar:" + label).id;
        auto& text = graph.addNode("m:FormLabel.Set Text");
        text.defaults["Text"] = timer.id;
        graph.connections = {{timeout, "Then", text.id, "In"}, {target, "Value", text.id, "Target"}};
    };
    addTimeout(form.timers[0], "PulseStatus");
    addTimeout(form.timers[1], "OnceStatus");

    auto& opening = form.logic.addEventGraph("Start once");
    const auto opened = opening.addNode("event:Form.Opened").id;
    const auto once = opening.addNode("hostvar:Timer.Once").id;
    auto& interval = opening.addNode("m:FormTimer.Set Interval");
    interval.defaults["Milliseconds"] = 130.0;
    const auto setInterval = interval.id;
    const auto start = opening.addNode("m:FormTimer.Start").id;
    opening.connections = {{opened, "Then", setInterval, "In"}, {once, "Value", setInterval, "Target"},
                           {setInterval, "Then", start, "In"}, {once, "Value", start, "Target"}};
    auto& stopping = form.logic.addEventGraph("Stop pulse");
    const auto clicked = stopping.addNode("event:Stop.Clicked").id;
    const auto pulse = stopping.addNode("hostvar:Timer.Pulse").id;
    const auto stop = stopping.addNode("m:FormTimer.Stop").id;
    const auto status = stopping.addNode("hostvar:PulseStatus").id;
    auto& stopped = stopping.addNode("m:FormLabel.Set Text");
    stopped.defaults["Text"] = "Stopped";
    stopping.connections = {{clicked, "Then", stop, "In"}, {pulse, "Value", stop, "Target"},
                            {stop, "Then", stopped.id, "In"}, {status, "Value", stopped.id, "Target"}};

    form.save("Timer-roundtrip.flowui");
    form = Form::load("Timer-roundtrip.flowui", standardControls());
    check(form.timers.size() == 2 && form.timers[0].name == "Refresh" && form.timers[0].startOnOpen &&
          form.timers[0].repeat && form.timers[0].intervalMs == 100 && form.timers[1].intervalMs == 0 &&
          !form.timers[1].repeat && !form.timers[1].startOnOpen,
          "timer settings must round-trip");

    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> worker;
    auto view = makeFormView(form, {}, {}, queue.dispatcher(), &worker);
    const auto& repeated = dynamic_cast<const glw::Label&>(*view->children()[0]);
    const auto& single = dynamic_cast<const glw::Label&>(*view->children()[1]);
    FormTestRoot root;
    root.mount(std::move(view));
    const auto executor = worker.lock();
    queue.applyNext(); // Dispatch Form.Opened and auto-start timers.
    queue.applyNext();
    check(repeated.text().source == "Pulse" && single.text().source.empty(),
          "repeating timers must fire without a UI scheduler");
    queue.applyNext();
    check(single.text().source == "Once", "Start must use the interval set from Logic");
    check(!queue.applyWithin(180ms), "an unchanged label must not wake the UI on each timeout");
    executor->postEvent("Stop.Clicked");
    queue.applyNext();
    check(repeated.text().source == "Stopped" && executor->waitIdle(2000) && !queue.applyWithin(280ms),
          "stopping a repeating timer must leave no future timeouts and a one-shot timer must fire once");
}

void checkZeroIntervalChart() {
    using namespace flowgui;
    auto form = Form::blank();
    form.root.items = {{.id = "Map", .content = Control{"TreeMap"}}, {.id = "Pie", .content = Control{"PieChart"}},
                       {.id = "Counter", .content = Control{"Label"}}};
    form.timers.push_back({.id = "Pulse", .intervalMs = 0, .startOnOpen = true});
    auto& graph = form.logic.addEventGraph();
    const auto tick = graph.addNode("event:Timer.Pulse.Timeout").id;
    const auto target = graph.addNode("hostvar:Map").id;
    auto& tile = graph.addNode("m:FormTreeMap.Set Tile Value");
    tile.defaults = {{"Level 1", "Live"}, {"Value", 7.0}};
    const auto update = tile.id;
    const auto second = graph.addNode("hostvar:Pie").id;
    auto& slice = graph.addNode("m:FormPieChart.Set Slice");
    slice.defaults = {{"Level 1", "Live"}, {"Value", 9.0}};
    const auto pieUpdate = slice.id;
    const auto label = graph.addNode("hostvar:Counter").id;
    auto& text = graph.addNode("m:FormLabel.Set Text");
    text.defaults["Text"] = "tick";
    graph.connections = {{tick, "Then", update, "In"}, {target, "Value", update, "Target"},
                         {update, "Then", pieUpdate, "In"}, {second, "Value", pieUpdate, "Target"},
                         {pieUpdate, "Then", text.id, "In"}, {label, "Value", text.id, "Target"}};
    auto& reset = form.logic.addEventGraph("Reset");
    const auto opened = reset.addNode("event:Form.Opened").id;
    const auto chart = reset.addNode("hostvar:Pie").id;
    const auto clear = reset.addNode("m:FormPieChart.Clear Slices").id;
    reset.connections = {{opened, "Then", clear, "In"}, {chart, "Value", clear, "Target"}};
    UiQueue queue;
    FormTestRoot root;
    std::weak_ptr<fg::AsyncExecutor> worker;
    auto view = makeFormView(form, {}, {}, queue.dispatcher(), &worker);
    const auto& tree = dynamic_cast<const glw::TreeMap&>(*view->children().front());
    const auto& pie = dynamic_cast<const glw::PieChart&>(*view->children()[1]);
    const auto& counter = dynamic_cast<const glw::Label&>(*view->children().back());
    root.mount(std::move(view));
    queue.applyNext();
    queue.applyNext(); // Form.Opened clears the chart before the timeouts.
    const auto executor = worker.lock();
    for (int i = 0; i < 100; ++i) check(executor->inspect([](fg::Executor&) {}), "timer must permit inspection");
    executor->stopEventTimers();
    check(executor->inspect([](fg::Executor&) {}), "timer must stop while UI is busy");
    queue.applyNext();
    queue.applyNext();
    queue.applyNext();
    check(queue.empty() && counter.text().source == "tick" && !tree.root().children.empty() && tree.root().children.back().value == 7.0 &&
          pie.sliceCount() && pie.slice(pie.sliceCount() - 1).value == 9.0, "zero interval writes should share a UI frame");
    executor->postEvent("Timer.Pulse.Timeout");
    check(executor->waitIdle(2000) && queue.empty(), "unchanged chart and label values must not post UI work");
    executor->postEvent("Form.Opened");
    executor->postEvent("Timer.Pulse.Timeout");
    check(executor->waitIdle(2000), "chart reset must complete");
    queue.applyNext();
    check(!pie.sliceCount(), "clearing slices must precede the next assignment");
    queue.applyNext();
    queue.applyNext();
    check(queue.empty() && pie.sliceCount() == 1 && pie.slice(0).value == 9.0,
          "clearing a chart must allow the same value to recreate its slice");
}

void checkLiveCharts(const std::string& path) {
    using namespace flowgui;
    auto form = Form::load(path, standardControls());
    auto& scrollSettings = form.layout("Distribution")->scroll;
    check(scrollSettings && scrollSettings->horizontal == glw::ScrollBarPolicy::Never &&
          scrollSettings->vertical == glw::ScrollBarPolicy::Auto, "scroll areas must use vertical scrolling by default");
    scrollSettings->horizontal = glw::ScrollBarPolicy::Always;
    form.save("Charts-roundtrip.flowui");
    form = Form::load("Charts-roundtrip.flowui", standardControls());
    check(form.layout("Distribution")->scroll->horizontal == glw::ScrollBarPolicy::Always,
          "a scroll area's scrollbar policies must survive saving");
    check(form.timers.front().intervalMs == 250, "the authored chart timer's interval must survive saving");
    form.timers.front().intervalMs = 100;

    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> worker;
    auto view = makeFormView(form, path, {}, queue.dispatcher(), &worker);
    auto& docks = dynamic_cast<glw::DockArea&>(*view->children().front());
    const auto dockContent = [&](const char* id) -> glw::Widget& {
        auto* tabs = docks.tabsOf(id);
        check(tabs != nullptr, "missing dashboard dock");
        return *tabs->panelContent(*tabs->indexOf(id));
    };
    auto& scroll = dynamic_cast<glw::ScrollArea&>(*dockContent("Distribution").children().front());
    auto& trend = dynamic_cast<glw::LineChart&>(*docks.center()->children()[1]);
    auto& bars = dynamic_cast<glw::BarChart&>(*dockContent("Regional").children().front());
    auto& pie = dynamic_cast<glw::PieChart&>(*scroll.content()->children()[0]->children().front());
    auto& tree = dynamic_cast<glw::TreeMap&>(*scroll.content()->children()[1]->children().front());
    auto& live = dynamic_cast<glw::CheckBox&>(*docks.center()->children()[0]->children()[1]);
    FormTestRoot root;
    root.mount(std::move(view));
    scroll.measure({300, 260});
    scroll.arrange({0, 0, 300, 260});
    scroll.setOffset({0, 160});
    check(scroll.offset().y == 160 && scroll.content()->bounds().top() < scroll.viewport().top(),
          "a docked scroll area must reveal content outside its viewport");

    const auto executor = worker.lock();
    const auto& web = trend.series()[0]->data();
    const auto first = web.size();
    queue.applyNext();
    for (int tick = 0; tick < 2; ++tick) {
        for (int i = 0; i < 6; ++i) queue.applyNext();
        check(executor->waitIdle(2000), "the chart timeout must finish");
    }
    const auto last = first + 1;
    check(web.size() == first + 2 && web.x(first) < web.x(last) && web.y(first) != web.y(last) &&
          bars.value(0, 0) == web.y(last) && pie.slice(0).value == web.y(last) &&
          tree.root().children[0].children[0].value == web.y(last),
          "each timeout must update all four charts with the same live sample");
    live.toggle();
    check(executor->waitIdle(2000) && !queue.applyWithin(std::chrono::milliseconds(230)),
          "clearing Live updates must pause the charts");
}

void checkEventsHistory(const std::string& path) {
    using namespace flowgui;
    auto form = Form::load(path, standardControls());
    auto& properties = form.find("Events")->control()->properties;
    check(properties["historyCapacity"].asInt() == 600, "Events must retain ten minutes at one sample per second");
    properties.set("historyCapacity", 25);
    check(form.timers.front().intervalMs == 1000, "Events must sample once per second");
    form.timers.front().intervalMs = 100;

    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> worker;
    auto view = makeFormView(form, path, {}, queue.dispatcher(), &worker);
    const auto& bars = dynamic_cast<const glw::BarChart&>(*view->children()[1]);
    auto& live = dynamic_cast<glw::CheckBox&>(*view->children()[0]->children()[1]);
    FormTestRoot root;
    root.mount(std::move(view));
    const auto counts = [&](std::size_t index) {
        return std::array{bars.value(0, index), bars.value(1, index), bars.value(2, index)};
    };
    std::vector<std::pair<std::string, std::array<double, 3>>> initial;
    for (std::size_t i = 0; i < bars.categoryCount(); ++i)
        initial.emplace_back(bars.category(i).source, counts(i));
    check(initial.size() == 24 && bars.following(), "Events must start with a full live view");

    const auto executor = worker.lock();
    queue.applyNext();
    const auto tick = [&] {
        queue.applyNext();
        check(executor->waitIdle(2000) && queue.empty(), "each Events timeout must make one chart update");
    };
    tick();
    const auto categories = bars.categoryView();
    check(bars.categoryCount() == 25 && categories.low == 1 && categories.span() == 24,
          "adding a sample must keep the view following the latest 24 categories");
    for (std::size_t i = 0; i < initial.size(); ++i)
        check(bars.category(i).source == initial[i].first && counts(i) == initial[i].second,
              "appending a stack must preserve every previous category and its values");
    const auto sample = counts(24);
    check(sample[0] >= 40 && sample[0] <= 120 && sample[1] >= 10 && sample[1] <= 60 &&
          sample[2] >= 0 && sample[2] <= 25, "the new stack must contain a sample from all three series");
    tick();
    check(bars.categoryCount() == 25 && bars.category(0).source == initial[1].first && counts(23) == sample,
          "reaching capacity must drop just the oldest sample");
    live.toggle();
    check(executor->waitIdle(2000) && !queue.applyWithin(std::chrono::milliseconds(230)),
          "clearing Live updates must pause Events");
    live.toggle();
    tick();
}

void checkImageUpdates(const std::string& plugins) {
    using namespace flowgui;
    auto form = Form::blank();
    auto embedded = fg::Json::object();
    embedded.set("data", fg::base64Encode("<svg xmlns='http://www.w3.org/2000/svg' width='60' height='40'><rect width='60' height='40' fill='red'/></svg>"));
    auto settings = fg::Json::object();
    settings.set("image", embedded);
    form.root.items = {{.id = "Photo", .content = Control{"Image", settings}},
                       {.id = "Copy", .content = Control{"Image"}}};
    auto& g = form.logic.addEventGraph();
    const auto opened = g.addNode("event:Form.Opened").id;
    const auto photo = g.addNode("hostvar:Photo").id;
    const auto copy = g.addNode("hostvar:Copy").id;
    {
        auto initial = form;
        auto& graph = initial.logic.graphs.back();
        const auto read = graph.addNode("m:FormImage.Get Image").id;
        const auto set = graph.addNode("m:FormImage.Set Image").id;
        graph.connections = {{opened, "Then", read, "In"}, {photo, "Value", read, "Target"},
                             {read, "Then", set, "In"}, {copy, "Value", set, "Target"}, {read, "Result", set, "Image"}};
        UiQueue queue;
        std::weak_ptr<fg::AsyncExecutor> worker;
        auto view = makeFormView(initial, {}, {}, queue.dispatcher(), &worker);
        worker.lock()->postEvent("Form.Opened");
        queue.applyNext();
        queue.applyNext();
        const auto& output = dynamic_cast<glw::ImageView&>(*view->children()[1]);
        check(output.imageSize().width == 60 && output.imageSize().height == 40 &&
              (output.picture().pixels()[0] & 255) == 255, "Get Image must preserve the embedded SVG source size");
    }
    const auto first = g.addNode("fn:Graphics.Create Image").id;
    g.nodes.back().defaults = {{"Width", 12}, {"Height", 3}};
    const auto last = g.addNode("fn:Graphics.Create Image").id;
    g.nodes.back().defaults = {{"Width", 18}, {"Height", 4}};
    g.connections = {{opened, "Then", first, "In"}, {first, "Then", last, "In"}};
    {
        // Hold the UI until the entire burst has been submitted.
        auto burst = form;
        auto& graph = burst.logic.graphs.back();
        auto prev = last;
        for (int i = 0; i < 64; ++i) {
            const auto set = graph.addNode("m:FormImage.Set Image").id;
            graph.connections.push_back({prev, "Then", set, "In"});
            graph.connections.push_back({photo, "Value", set, "Target"});
            graph.connections.push_back({i == 63 ? last : first, "Image", set, "Image"});
            prev = set;
        }
        UiQueue queue;
        std::weak_ptr<fg::AsyncExecutor> worker;
        auto view = makeFormView(burst, {}, plugins, queue.dispatcher(), &worker);
        auto& output = dynamic_cast<glw::ImageView&>(*view->children()[0]);
        worker.lock()->postEvent("Form.Opened");
        check(worker.lock()->waitIdle(3000), "Set Image must not wait for the UI");
        queue.applyNext();
        check(queue.empty() && output.imageSize().width == 18, "only the last pending image should reach the view");
    }
    const auto set = g.addNode("m:FormImage.Set Image").id;
    const auto get = g.addNode("m:FormImage.Get Image").id;
    const auto clear = g.addNode("m:FormImage.Clear Image").id;
    const auto replace = g.addNode("m:FormImage.Set Image").id;
    const auto duplicate = g.addNode("m:FormImage.Set Image").id;
    g.connections.insert(g.connections.end(), {
        {last, "Then", set, "In"}, {photo, "Value", set, "Target"}, {last, "Image", set, "Image"},
        {set, "Then", get, "In"}, {photo, "Value", get, "Target"},
        {get, "Then", clear, "In"}, {photo, "Value", clear, "Target"},
        {clear, "Then", replace, "In"}, {photo, "Value", replace, "Target"}, {first, "Image", replace, "Image"},
        {replace, "Then", duplicate, "In"}, {copy, "Value", duplicate, "Target"}, {get, "Result", duplicate, "Image"}
    });
    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> worker;
    auto view = makeFormView(form, {}, plugins, queue.dispatcher(), &worker);
    worker.lock()->postEvent("Form.Opened");
    queue.applyNext(); // first batch
    queue.applyNext(); // Get Image
    check(worker.lock()->waitIdle(3000), "Clear and Set should complete before the UI drains");
    queue.applyNext(); // Clear followed by replacement
    queue.applyNext(); // copy the snapshot into a separate view
    check(queue.empty() && dynamic_cast<glw::ImageView&>(*view->children()[0]).imageSize().width == 12 &&
          dynamic_cast<glw::ImageView&>(*view->children()[1]).imageSize().width == 18,
          "a read must preserve the snapshot preceding the clear and replacement");
}

void checkItemForms(const std::filesystem::path& examples, const std::string& plugins) {
    using namespace flowgui;
    auto project = std::make_shared<FormProject>(FormProject::load((examples / "DownloadQueue.flowui").string(), standardControls()));
    check(project->subset("F1").forms.size() == 2, "item template missing from subset");
    auto imported = FormProject::blank();
    imported.import(*project);
    imported.validate();
    bool rejected = false;
    try { project->erase("F2"); } catch (const std::exception&) { rejected = true; }
    check(rejected, "deleting a referenced item form should fail");

    UiQueue queue;
    FormTestRoot ui;
    std::weak_ptr<fg::AsyncExecutor> worker;
    const auto drain = [&] {
        using namespace std::chrono_literals;
        const auto deadline = std::chrono::steady_clock::now() + 4s;
        do {
            ui.root().layout();
            if (queue.empty() && worker.lock()->waitIdle(5) && queue.empty()) return;
            queue.applyWithin(5ms);
        } while (std::chrono::steady_clock::now() < deadline);
        check(false, "item form did not settle");
    };
    const auto card = [](glw::Widget* cell) -> glw::Widget& {
        check(cell != nullptr, "missing visible item cell");
        while (cell->children().size() != 4) {
            glw::Widget* visible = nullptr;
            for (const auto& child : cell->children()) {
                if (!child->visible()) continue;
                check(!visible, "more than one card in a recycled cell");
                visible = child.get();
            }
            if (!visible) throw std::runtime_error(std::string("expected transfer card inside ") + typeid(*cell).name());
            cell = visible;
        }
        return *cell;
    };
    const auto caption = [&](glw::Widget* cell) {
        return dynamic_cast<glw::Label&>(*card(cell).children()[0]).text().source;
    };
    const auto progress = [&](glw::Widget* cell) {
        return dynamic_cast<glw::ProgressBar&>(*card(cell).children()[1]).value();
    };
    const auto click = [&](glw::Widget* cell, int index) {
        dynamic_cast<glw::Button&>(*card(cell).children()[index]).click();
        drain();
    };
    auto view = makeProjectView(project, {}, plugins, queue.dispatcher(), &worker);
    auto& list = dynamic_cast<glw::ListView&>(*view->children()[2]);
    ui.root().setSize({920, 500});
    ui.mount(std::move(view));
    drain();
    check(list.model()->count() == 3 && caption(list.rowWidget(1)) == "Icons.zip", "list context was not bound");
    click(list.rowWidget(1), 2);
    check(progress(list.rowWidget(0)) == 35 && progress(list.rowWidget(1)) == 100, "shared controls leaked between items");
    list.setSortOrder(glw::SortOrder::Descending);
    list.setFilter([](std::size_t i) { return i != 1; });
    drain();
    check(!list.rowWidget(1), "filtered item still visible");
    list.setFilter({});
    drain();
    check(progress(list.rowWidget(1)) == 100, "item state lost after filtering");
    click(list.rowWidget(1), 3);
    check(list.model()->count() == 2 && caption(list.rowWidget(1)) == "Release notes.txt",
          "item message targeted a different row after sorting");

    // A user edit and a typed field must both follow the model item across unmounts.
    auto editable = std::make_shared<FormProject>(*project);
    editable->forms.at("F2").find("Remove")->content = Control{"CheckBox"};
    auto& events = editable->logic.graphs.back();
    events.findNode(11)->def = "event:F2/Remove.Toggled";
    events.findNode(12)->def = "form.set-item-field";
    events.findNode(12)->defaults = {{"Name", "done"}};
    events.findNode(12)->typeArgs["T"] = "bool";
    events.connections.push_back({11, "Checked", 12, "Value"});
    events.findNode(5)->def = "form.get-item-field";
    events.findNode(5)->typeArgs["T"] = "bool";
    events.findNode(5)->defaults = {{"Name", "done"}, {"Default", false}};
    std::erase_if(events.connections, [](const auto& link) { return link.toNode == 5 || link.fromNode == 5; });
    events.connections.push_back({5, "Value", 6, "Condition"});
    auto editView = makeProjectView(editable, {}, plugins, queue.dispatcher(), &worker);
    auto& editList = dynamic_cast<glw::ListView&>(*editView->children()[2]);
    ui.mount(std::move(editView));
    drain();
    const auto flag = [&](int i) -> glw::CheckBox& {
        return dynamic_cast<glw::CheckBox&>(*card(editList.rowWidget(i)).children()[3]);
    };
    flag(1).toggle();
    drain();
    editList.setFilter([](std::size_t i) { return i != 1; });
    drain();
    editList.setFilter({});
    drain();
    check(flag(1).checked() && !flag(0).checked() && progress(editList.rowWidget(1)) == 100 &&
          progress(editList.rowWidget(0)) == 35, "typed field or editable control leaked across recycled rows");

    auto large = std::make_shared<FormProject>(*project);
    auto items = fg::Json::array();
    for (int i = 0; i < 10000; ++i) {
        auto item = fg::Json::object();
        item.set("id", std::to_string(i));
        items.push(std::move(item));
    }
    large->forms.at("F1").find("Queue")->control()->properties.set("items", std::move(items));
    large->logic.graphs.front().findNode(3)->def = "m:FormListView.Set Selected Key";
    auto manyView = makeProjectView(large, {}, plugins, queue.dispatcher(), &worker);
    auto& many = dynamic_cast<glw::ListView&>(*manyView->children()[2]);
    ui.mount(std::move(manyView));
    drain();
    check(many.model()->count() == 10003 && !many.rowWidget(10000), "offscreen item instantiated");
    for (int pass = 0; pass < 3; ++pass) {
        many.scrollTo(10002);
        drain();
        if (!pass) click(many.rowWidget(10001), 2);
        check(progress(many.rowWidget(10001)) == 100, "recycled item lost its own state");
        many.scrollTo(0);
        drain();
        check(many.rowWidget(0) && !many.rowWidget(10001) && many.children().size() < 64,
              "list created widgets proportional to item count");
    }

    auto mixed = std::make_shared<FormProject>(*project);
    auto& main = mixed->forms.at("F1");
    main.root.items = {{.id = "Tree", .content = Control{"TreeView"}},
                       {.id = "Table", .content = Control{"TableView", fg::Json::parse(R"({"columns":[{"id":"job","label":"Job"}],"editable":true})")}}};
    mixed->logic.graphs.erase(mixed->logic.graphs.begin());
    auto& g = mixed->logic.addEventGraph("Jobs");
    auto last = g.addNode("event:Form.Opened").id;
    const auto treeId = g.addNode("hostvar:Tree").id;
    const auto tableId = g.addNode("hostvar:Table").id;
    const auto next = [&](const char* name, fg::NodeId target) -> fg::Node& {
        auto& node = g.addNode(name);
        g.connections.push_back({last, "Then", node.id, "In"});
        g.connections.push_back({target, "Value", node.id, "Target"});
        last = node.id;
        return node;
    };
    next("m:FormTreeView.Add Node", treeId).defaults = {{"Key", "a"}, {"Text", "Tree item"}, {"Form", "form:F2"}};
    next("m:FormTableView.Add Row", tableId);
    next("m:FormTableView.Add Row", tableId);
    next("m:FormTableView.Set Cell", tableId).defaults = {{"Row", 1}, {"Column", "job"}, {"Text", "Cell item"}, {"Form", "form:F2"}};
    next("m:FormTableView.Remove Row", tableId).defaults = {{"Row", 0}};
    last = g.addNode("event:Tree.Item Message").id;
    const auto treeMessage = last;
    next("m:FormTreeView.Remove Node", treeId);
    g.connections.push_back({treeMessage, "Key", last, "Key"});
    last = g.addNode("event:Table.Cell Message").id;
    const auto cellMessage = last;
    next("m:FormTableView.Set Cell", tableId);
    for (auto pin : {"Row", "Column"}) g.connections.push_back({cellMessage, pin, last, pin});
    g.connections.push_back({cellMessage, "Message", last, "Text"});
    auto mixedView = makeProjectView(mixed, {}, plugins, queue.dispatcher(), &worker);
    auto& tree = dynamic_cast<glw::TreeView&>(*mixedView->children()[0]);
    auto& table = dynamic_cast<glw::TableView&>(*mixedView->children()[1]);
    ui.mount(std::move(mixedView));
    drain();
    check(caption(tree.table().cellWidget(0, 0)) == "Tree item" && caption(table.cellWidget(0, 0)) == "Cell item",
          "tree or table did not instantiate the requested form");
    check(table.contentWidth(0) > 0 && tree.table().contentWidth(0) > 0 && queue.empty(),
          "measuring a column started a hidden form");
    click(tree.table().cellWidget(0, 0), 3);
    check(!tree.table().cellWidget(0, 0), "tree message lost the key");
    click(table.cellWidget(0, 0), 3);
    auto* cell = table.cellWidget(0, 0);
    check(cell && cell->children().size() == 1 && dynamic_cast<glw::Label&>(*cell->children()[0]).text().source == "Remove",
          "cell message lost row or column after deletion");
}

void checkCanvasDrawing(const std::string& plugins) {
    using namespace flowgui;
    auto form = Form::blank();
    form.root.items = {{.id = "Board", .content = Control{"Canvas"}}, {.id = "Preview", .content = Control{"Image"}}};
    auto& g = form.logic.addEventGraph();
    auto ev = g.addNode("event:Form.Opened").id;
    auto board = g.addNode("hostvar:Board").id;
    auto preview = g.addNode("hostvar:Preview").id;
    auto line = g.addNode("m:Graphics.Painter.Draw Line").id;
    g.nodes.back().defaults = {{"Key", "path"}, {"End", "74, 49"}, {"Pen", "#11BBAA, 3"}};
    auto stamp = g.addNode("graphics.decode").id;
    g.nodes.back().defaults["Bytes"] = fg::Bytes("<svg xmlns='http://www.w3.org/2000/svg' width='8' height='8'><circle cx='4' cy='4' r='3' fill='red'/></svg>");
    auto add = g.addNode("m:Graphics.Painter.Draw Image").id;
    g.nodes.back().defaults = {{"Key", "stamp"}, {"Destination", "0, 0, 8, 8"}};
    auto caption = g.addNode("m:Graphics.Painter.Draw Text").id;
    g.nodes.back().props["split.in.Font"] = "1";
    g.nodes.back().defaults = {{"Text", "Hi"}, {"Position", "48, 0"}, {"Font.Size", 14.}, {"Font.Italic", true}};
    auto toImage = g.addNode("m:Graphics.Painter.Snapshot").id;
    g.nodes.back().defaults = {{"Size", "75, 50"}};
    auto display = g.addNode("m:FormImage.Set Image").id;
    auto press = g.addNode("event:Board.Pressed").id;
    g.nodes.back().props["split.out.Position"] = "1";
    auto move = g.addNode("m:Graphics.Painter.Draw Line").id;
    g.nodes.back().props["split.in.Start"] = "1";
    g.nodes.back().defaults = {{"Key", "path"}, {"End", "74, 49"}, {"Pen", "#FF0000, 4"}};
    g.connections = {
        {ev, "Then", line, "In"}, {board, "Value", line, "Target"}, {line, "Then", stamp, "In"},
        {stamp, "Then", add, "In"}, {stamp, "Image", add, "Image"}, {board, "Value", add, "Target"},
        {add, "Then", caption, "In"}, {board, "Value", caption, "Target"},
        {caption, "Then", toImage, "In"}, {board, "Value", toImage, "Target"},
        {toImage, "Then", display, "In"}, {preview, "Value", display, "Target"}, {toImage, "Image", display, "Image"},
        {press, "Then", move, "In"}, {board, "Value", move, "Target"},
        {press, "Position.X", move, "Start.X"}, {press, "Position.Y", move, "Start.Y"},
        {move, "Then", toImage, "In"}
    };
    UiQueue queue;
    FormTestRoot ui;
    std::weak_ptr<fg::AsyncExecutor> worker;
    auto view = makeFormView(form, {}, plugins, queue.dispatcher(), &worker);
    auto& output = dynamic_cast<glw::ImageView&>(*view->children()[1]);
    auto& canvas = dynamic_cast<glw::Canvas&>(*view->children()[0]);
    worker.lock()->postEvent("Form.Opened");
    check(worker.lock()->waitIdle(3000), "drawing on Canvas must not wait for the UI");
    queue.applyNext();
    queue.applyNext();
    check(queue.empty() && output.imageSize().width == 75 && output.imageSize().height == 50,
          "one canvas refresh and one image update per burst");
    check((output.picture().pixels()[4 * 75 + 4] & 0xff) > 200, "an embedded SVG should be drawn into the snapshot");
    check(output.picture().pixels()[24 * 75 + 36] != 0, "the line should be visible");
    worker.lock()->postEvent("Board.Pressed", {"0, 49"});
    check(worker.lock()->waitIdle(3000), "canvas point handler must finish");
    queue.applyNext();
    queue.applyNext();
    check(output.picture().pixels()[24 * 75 + 36] == 0 && (output.picture().pixels()[48 * 75 + 36] & 255) > 200,
          "a keyed shape must move without leaving the previous shape behind");
    ui.root().setSize({500, 300});
    ui.mount(std::move(view));
    glw::paint::DrawList list;
    ui.root().paint(list);
    canvas.setZoom(4, glw::Point{});
    list.clear();
    ui.root().paint(list);
    check(std::ranges::any_of(list.vertices, [](const auto& v) {
        return v.kind == static_cast<float>(glw::paint::VertexKind::Field);
    }), "zoomed Canvas should draw text with distance fields");
}

void checkApplicationLogic() {
    using namespace flowgui;
    auto model = FormProject::blank();
    auto part = Form::blank();
    part.logic.name = "Part";
    part.root.items = {{.id = "Tap", .title = "Tap", .content = Control{"Button"}}};
    const auto child = model.add(part);
    auto& main = model.forms.at(model.startup);
    main.root.items = {
        {.id = "Tap", .title = "Main", .content = Control{"Button"}},
        {.id = "First", .content = Control{"UserControl", fg::Json::object()}},
        {.id = "Second", .content = Control{"UserControl", fg::Json::object()}}
    };
    for (const auto* key : {"First", "Second"}) main.find(key)->control()->properties.set("source", "form:" + child);
    model.logic.variables.push_back({"Count", "int", 0});
    auto& fn = model.logic.addFunction("Increase");
    const auto entry = fn.nodes.front().id;
    const auto step = fn.addNode("math.increment").id;
    auto& count = fn.addNode("var.get");
    count.props = {{"scope", "global"}, {"name", "Count"}};
    fn.connections = {{entry, "Then", step, "In"}, {step, "Then", fn.nodes[1].id, "In"}};
    fn.connections.push_back({count.id, "Value", step, "Value"});
    auto& g = model.logic.addEventGraph();
    const auto handler = [&](const std::string& key) {
        auto ev = g.addNode("event:" + key + ".Clicked").id;
        auto& call = g.addNode("func.call");
        call.props["function"] = "Increase";
        const auto callId = call.id;
        auto target = g.addNode("hostvar:" + key).id;
        auto& set = g.addNode("m:FormButton.Set Text");
        set.defaults["Text"] = "Updated";
        g.connections.push_back({ev, "Then", callId, "In"});
        g.connections.push_back({callId, "Then", set.id, "In"});
        g.connections.push_back({target, "Value", set.id, "Target"});
    };
    handler("Tap");
    handler(formKey(child, "Tap"));
    // Reach the main form's button from the child handler as well.
    const auto afterChild = g.nodes.back().id;
    const auto mainButton = g.addNode("hostvar:Tap").id;
    auto& report = g.addNode("m:FormButton.Set Text");
    report.defaults["Text"] = "From child";
    g.connections.push_back({afterChild, "Then", report.id, "In"});
    g.connections.push_back({mainButton, "Value", report.id, "Target"});
    model.save("AppLogic.flowui");
    auto project = std::make_shared<FormProject>(FormProject::load("AppLogic.flowui", standardControls()));
    check(project->logic.variables.size() == 1 && project->logic.graphs.size() == 2 &&
          project->forms.at(child).logic.graphs.empty(), "expected one project script");
    checkProject(*project, {}, {});
    auto imported = *project;
    imported.import(*project);
    checkProject(imported, {}, {});
    check(imported.logic.variables.size() == 2 && imported.logic.graphs.size() == 4, "import lost graphs or variables");
    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> weak;
    auto view = makeProjectView(project, {}, {}, queue.dispatcher(), &weak);
    auto worker = weak.lock();
    check(bool(worker), "missing application executor");
    auto& root = dynamic_cast<glw::Button&>(*view->children()[0]);
    auto& left = dynamic_cast<glw::Button&>(*view->children()[1]->children()[0]->children()[0]);
    auto& right = dynamic_cast<glw::Button&>(*view->children()[2]->children()[0]->children()[0]);
    auto& debugger = worker->debugger();
    debugger.setBreakpoint("Increase", step, true);
    worker->inspect([&](auto& ex) { ex.instance().setDebugHooks(&debugger); });
    left.click();
    root.click();
    const auto paused = [&](int expected) {
        fg::AsyncExecutor::Handle handle = 0;
        for (int i = 0; i < 100 && !handle; ++i) {
            worker->inspect([&](fg::Executor& ex) {
                for (auto h : {1u, 2u}) {
                    if (auto task = ex.task(h); task && task->state() == fg::TaskState::Paused &&
                        task->currentGraph() == "Increase" && task->currentNode() == step &&
                        ex.instance().getVariable("Count").toInt() == expected) handle = h;
                }
            });
        }
        check(handle != 0, "same function breakpoint must inspect the shared variable for both forms");
        worker->resume(handle);
    };
    paused(0);
    paused(1);
    check(worker->waitIdle(5000), "application did not resume");
    queue.applyNext();
    queue.applyNext();
    check(root.text().source == "From child", "child event could not update a control in another form");
    queue.applyNext();
    check(left.text().source == "Updated" && root.text().source == "Updated" && right.text().source == "Tap",
          "same-ID controls or separate instances were mixed up");
    int64_t result = 0;
    worker->inspect([&](auto& ex) { result = ex.instance().getVariable("Count").toInt(); });
    check(result == 2, "variable was not shared");
}

void checkFormComposition(const std::string& plugins) {
    using namespace flowgui;
    namespace fs = std::filesystem;
    auto child = Form::blank();
    child.root.items = {{.id = "Send", .title = "Send", .content = Control{"Button"}}};
    auto& sendGraph = child.logic.addEventGraph();
    const auto clicked = sendGraph.addNode("event:Send.Clicked").id;
    const auto send = sendGraph.addNode("form.send-to-parent").id;
    sendGraph.nodes.back().defaults["Message"] = "Selection";
    sendGraph.connections = {{clicked, "Then", send, "In"}};
    fs::create_directories("Components");
    child.save("Components/Child.flowui");

    auto parent = Form::blank();
    parent.root.items = {
        {.id = "Child", .content = Control{"UserControl", fg::Json::parse(R"({"source":"Child.flowui"})")}},
        {.id = "Result", .title = "Waiting", .content = Control{"Label"}}
    };
    auto& graph = parent.logic.addEventGraph();
    const auto event = graph.addNode("event:Child.Message").id;
    const auto target = graph.addNode("hostvar:Result").id;
    const auto set = graph.addNode("m:FormLabel.Set Text").id;
    graph.connections = {{event, "Then", set, "In"}, {target, "Value", set, "Target"}, {event, "Message", set, "Text"}};
    const std::string path = "Components/Parent.flowui";
    parent.save(path);
    const auto restored = Form::load(path, standardControls());
    checkForm(restored, path, {});
    {
        UiQueue queue;
        FormTestRoot ui;
        auto view = makeFormView(restored, path, {}, queue.dispatcher());
        auto& embedded = *view->children()[0]->children()[0];
        dynamic_cast<glw::Button&>(*embedded.children()[0]).click();
        queue.applyNext();
        queue.applyNext();
        check(dynamic_cast<glw::Label&>(*view->children()[1]).text().source == "Selection",
              "the child message must reach the parent graph");
    }

    // Import copies both the embedded definition and graph references into a single file.
    auto project = FormProject::load(path, standardControls());
    check(project.forms.size() == 2, "legacy child was not imported");
    const auto main = project.startup;
    auto& root = project.forms.at(main);
    const auto reference = root.find("Child")->control()->properties["source"].asString();
    const auto part = reference.substr(5);
    project.forms.at(part).logic.name = "Reusable";
    check(project.resolve(reference).logic.name == "Reusable", "rename broke an embedded instance");
    check(!project.canEmbed(main, main) && !project.canEmbed(part, main), "recursive embedding should be disabled");
    auto& open = project.logic.graphs.back().addNode("form.open");
    open.defaults["Form"] = reference;
    auto& closed = project.logic.addEventGraph("Closed");
    auto close = closed.addNode("event:" + formKey(part, "Form.Closed")).id;
    auto finish = closed.addNode("std.exit").id;
    closed.nodes.back().defaults["Form"] = "form:" + main;
    closed.connections = {{close, "Then", finish, "In"}, {close, "Exit Code", finish, "Exit Code"}};
    project.save("Packaged.flowui");
    auto packaged = FormProject::load("Packaged.flowui", standardControls());
    checkProject(packaged, "Packaged.flowui", {});
    auto thumb = formThumbnail(packaged, main);
    check(dynamic_cast<glw::Button&>(*thumb->children()[0]->children()[0]).text().source == "Send",
          "designer should show the embedded controls");
    bool blocked = false;
    try { packaged.erase(part); } catch (const std::runtime_error&) { blocked = true; }
    check(blocked, "deleting a referenced form must be blocked");
    auto cyclic = packaged;
    cyclic.forms.at(part).find("Send")->content = Control{"UserControl", fg::Json::object()};
    cyclic.forms.at(part).find("Send")->control()->properties.set("source", "form:" + main);
    blocked = false;
    try { cyclic.validate(); } catch (const std::runtime_error&) { blocked = true; }
    check(blocked, "cyclic project accepted");
    auto dest = FormProject::blank();
    auto withRequirements = packaged;
    withRequirements.logic.extensions = {{"demo.meters", "^1.1.0", "1.2.0", true}};
    dest.logic.extensions = {{"demo.meters", "^2.0.0", {}, false}};
    blocked = false;
    try { dest.import(withRequirements); } catch (const std::runtime_error&) { blocked = true; }
    check(blocked && dest.forms.size() == 1 && dest.logic.extensions.front().version == "^2.0.0",
          "an incompatible extension must stop import before adding forms");
    dest.logic.extensions = {{"demo.storage", "1.0.0", {}, false}};
    const auto imported = dest.import(withRequirements);
    dest.startup = imported;
    const auto exported = dest.subset(imported);
    const auto& importedRoot = exported.forms.at(imported);
    const auto link = importedRoot.find("Child")->control()->properties["source"].asString();
    check(exported.forms.size() == 2 && link != reference && exported.resolve(link).logic.name == "Reusable",
          "import must remap references and export only the selected form and its dependencies");
    const auto& graphs = exported.logic.graphs;
    check(graphs.at(graphs.size() - 2).nodes.back().defaults.at("Form").str() == link, "graph link not remapped");
    check(graphs.back().nodes.front().def == "event:" + formKey(link.substr(5), "Form.Closed"), "Closed event owner not remapped");
    check(graphs.back().nodes.back().defaults.at("Form").str() == "form:" + imported, "Close Form target not remapped");
    dest.save("Combined.flowui");
    const auto combined = FormProject::load("Combined.flowui", standardControls());
    check(combined.startup == imported, "wrong startup form after save");
    check(combined.logic.extensions.size() == 2 && combined.logic.extensions == exported.logic.extensions &&
          combined.logic.extensions.back() == withRequirements.logic.extensions.front(), "form requirements lost on import or save");

    auto& properties = parent.find("Child")->control()->properties;
    properties.set("source", fs::absolute("Components/Child.flowui").string());
    parent.rebaseUserControls({}, path);
    check(properties["source"].asString() == "Child.flowui", "first save must make a local form reference portable");
    parent.rebaseUserControls(path, "ParentCopy.flowui");
    check(properties["source"].asString() == "Components/Child.flowui", "Save As must keep the original child");
    properties.set("source", "./Parent.flowui");
    parent.save(path);
    bool rejected = false;
    try { checkForm(parent, path, {}); }
    catch (const std::runtime_error& e) { rejected = std::string_view(e.what()).starts_with("Recursive form reference"); }
    check(rejected, "recursive user controls must be rejected before execution");

    // Keep the fixture separate from the application's installed plugins.
    fg::Runtime installed;
    fg::extensions::loadModules(installed, fg::extensions::bundledPackages(plugins));
    const auto& names = installed.loadedPlugins();
    const auto provider = std::ranges::find(names, "FileSystem");
    check(provider != names.end(), "missing FileSystem plugin");
    const fs::path file(installed.loadedPluginFiles().at(std::size_t(provider - names.begin())));
    const auto copy = fs::path("PalettePlugins") / file.filename();
    const auto folder = fs::path(copy).replace_extension(".controls");
    fs::create_directories(folder);
    fs::copy_file(file, copy, fs::copy_options::overwrite_existing);
    child.save((folder / "Child.flowui").string());
    properties.set("source", "plugin:FileSystem/Child.flowui");
    parent.rebaseUserControls(path, "ParentCopy.flowui");
    checkForm(parent, path, "PalettePlugins");
    packaged.save((folder / "Child.flowui").string());
    checkForm(parent, path, "PalettePlugins");
}

void checkEmbeddedSlots(const flowgui::FormProject& sample) {
    using namespace flowgui;
    for (const bool preview : {false, true}) {
        auto project = std::make_shared<FormProject>(sample);
        auto& layout = project->forms.at(project->startup).root;
        auto& first = layout.items[0].placement;
        auto& second = layout.items[1].placement;
        UiQueue queue;
        FormTestRoot ui;
        const auto mount = [&] {
            ui.mount(preview ? formThumbnail(*project, project->startup) :
                              makeProjectView(project, {}, {}, queue.dispatcher()));
        };
        const auto resize = [&](float width, float height) {
            ui.root().setSize({width, height});
            ui.root().layout();
            const auto slots = ui.root().content()->children();
            check(slots[0]->bounds().bottom() + layout.spacing <= slots[1]->bounds().top(),
                  "embedded forms must retain the host layout spacing");
            if (!preview) {
                for (std::size_t i = 0; i < 2; ++i)
                    check(slots[i]->children().front()->size() == slots[i]->size(),
                          "the entire embedded form must fill its assigned slot");
            }
            return std::pair{slots[0]->size(), slots[1]->size()};
        };
        mount();
        const auto compact = resize(380, 320);
        const auto large = resize(740, 600);
        check(compact.first == compact.second && large.first == large.second &&
              large.first.height == compact.first.height && large.first.width == compact.first.width + 360,
              "Guest List cards should fit their content vertically and fill the available width");
        check(resize(380, 320) == compact, "guest card dimensions drifted after resizing");

        first.setMode(false, layout.kind, SlotMode::Fixed, 140);
        second.setMode(false, layout.kind, SlotMode::Fill);
        mount();
        const auto small = resize(380, 360);
        const auto tall = resize(380, 600);
        check(small.first.height == 140 && tall.first.height == 140 &&
              tall.second.height == small.second.height + 240,
              "two instances of one form must obey their own Fixed and Fill slots");

        first.setMode(false, layout.kind, SlotMode::Automatic);
        second.setMode(false, layout.kind, SlotMode::Automatic);
        mount();
        const auto automatic = resize(380, 600);
        const auto slots = ui.root().content()->children();
        check(automatic.first.height == automatic.second.height && automatic.first.height > compact.first.height &&
              slots[0]->minimumLayoutSize().height >= compact.first.height,
              "automatic slots must expand equally and propagate the child layout minimum");
    }
}

void checkDiskAnalyser(const std::filesystem::path& examples, const std::string& plugins) {
    using namespace flowgui;
    const auto path = (examples / "DiskAnalyser.flowui").string();
    auto project = std::make_shared<FormProject>(FormProject::load(path, standardControls()));
    const std::filesystem::path fixture = "DiskAnalyserFixture";
    std::filesystem::create_directories(fixture / "Nested");
    std::ofstream(fixture / "sample.txt", std::ios::binary) << "abc";
    std::ofstream(fixture / "Nested" / "sample.txt", std::ios::binary) << "abcde";
    project->forms.at(project->startup).find("RootPath")->control()->properties.set("text", "DiskAnalyserFixture/");
    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> worker;
    auto view = makeProjectView(project, path, plugins, queue.dispatcher(), &worker);
    auto& analyse = dynamic_cast<glw::Button&>(*view->children().front()->children().back());
    auto& chart = dynamic_cast<glw::PieChart&>(*view->children().back());
    analyse.click();
    check(worker.lock()->waitIdle(5000), "Disk Analyser scan timed out");
    while (!queue.empty()) queue.applyNext();
    check(chart.sliceCount() == 2 && chart.slice(0).label.source == "Nested" &&
          chart.slice(0).children.size() == 1 && chart.slice(0).total() == 5 && chart.slice(1).value == 3,
          "Disk Analyser should keep files with identical names in their own folders");
}

void checkTextFileCompare(const std::filesystem::path& examples, const std::string& plugins) {
    using namespace flowgui;
    const auto path = (examples / "TextFileCompare.flowui").string();
    auto project = std::make_shared<FormProject>(FormProject::load(path, standardControls()));
    auto& form = project->forms.at(project->startup);
    const std::string a = "CompareOriginal.txt", b = "CompareRevised.txt";
    form.find("LineEdit1")->control()->properties.set("text", a);
    form.find("LineEdit2")->control()->properties.set("text", b);
    form.find("Filter")->control()->properties.set("text", "log");
    // All individual lines fit in a string. The files are larger than the
    // FlowGUI single-string limit, so joining them before filtering fails.
    const std::string skip(510000, 'x');
    std::string tail;
    for (int i = 0; i < 40; ++i) tail += "\nlog unchanged";
    std::ofstream(a, std::ios::binary) << skip << "\r\nlog A\r\n" << skip << "\r\nlog port 80 on old" << tail;
    std::ofstream(b, std::ios::binary) << skip << "\n" << skip << "\nlog A\nlog added\nlog port 81 on new" << tail;
    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> worker;
    auto view = makeProjectView(project, path, plugins, queue.dispatcher(), &worker);
    std::vector<glw::TextEdit*> panes;
    glw::Button* compare = nullptr;
    glw::StatusBar* status = nullptr;
    auto find = [&](auto& self, glw::Widget& widget) -> void {
        if (auto* edit = dynamic_cast<glw::TextEdit*>(&widget)) panes.push_back(edit);
        if (auto* button = dynamic_cast<glw::Button*>(&widget); button && button->text().source == "Compare") compare = button;
        if (auto* bar = dynamic_cast<glw::StatusBar*>(&widget)) status = bar;
        for (const auto& child : widget.children()) self(self, *child);
    };
    find(find, *view);
    check(panes.size() == 2 && compare && status, "missing comparison controls");
    FormTestRoot ui;
    ui.root().setSize({960, 480});
    ui.mount(std::move(view));
    auto run = [&] {
        compare->click();
        using namespace std::chrono_literals;
        const auto deadline = std::chrono::steady_clock::now() + 10s;
        int actions = 0;
        while (!queue.empty() || !worker.lock()->waitIdle(0) || !queue.empty()) {
            check(std::chrono::steady_clock::now() < deadline, "comparison timed out");
            if (queue.applyWithin(2ms)) ++actions;
        }
        ui.root().layout();
        return actions;
    };
    run();
    auto& left = *panes[0];
    auto& right = *panes[1];
    check(left.text() == "log A\n\nlog port 80 on old" + tail && right.text() == "log A\nlog added\nlog port 81 on new" + tail,
          "comparison did not filter and align file contents");
    const auto faint = left.blockStyleAt({2, 1}).background;
    const auto strong = left.blockStyleAt({2, 9}).background;
    const auto added = right.blockStyleAt({1, 0}).background;
    check(faint && strong && added && strong->a > faint->a && strong->r > strong->g && added->g > added->r &&
          left.blockStyleAt({2, 12}).background == faint && left.blockStyleAt({2, 15}).background == strong &&
          !left.blockStyleAt({0, 0}).background, "inline highlights should distinguish both changed words and unchanged text");
    check(status->message() && status->message()->source.starts_with("Changed rows: 2"), "incorrect change count");
    // The sample must reject binary input before the filter or the diff can
    // hand any of its bytes to the text editors. Preserve the last good result.
    const auto previousLeft = left.text(), previousRight = right.text();
    const std::string fontHeader("\0\1\0\0\0\x10\0\x80", 8);
    std::ofstream(a, std::ios::binary) << fontHeader;
    std::ofstream(b, std::ios::binary) << fontHeader;
    run();
    check(status->message() && status->message()->source.find("UTF-8") != std::string::npos &&
          left.text() == previousLeft && right.text() == previousRight, "binary input did not stop the comparison");
    std::ofstream(a, std::ios::binary) << "log A\nlog port 80 on old" << tail;
    std::ofstream(b, std::ios::binary) << "log first\nlog invalid \xff";
    run();
    check(status->message() && status->message()->source.find("UTF-8") != std::string::npos &&
          left.text() == previousLeft && right.text() == previousRight, "invalid revised file was not rejected");
    left.setVerticalOffset(87);
    check(right.verticalOffset() == 87, "left scroll did not reach right editor");
    right.setVerticalOffset(45);
    check(left.verticalOffset() == 45, "right scroll did not reach left editor");
    std::ofstream(b, std::ios::binary) << "log A\nlog port 80 on old" << tail;
    run();
    check(left.text() == right.text() && !left.verticalOffset() && !left.blockStyleAt({1, 9}).background &&
          status->message()->source.starts_with("Changed rows: 0"), "repeat comparison retained previous results");
    std::ofstream(a, std::ios::binary) << "ignored";
    std::ofstream(b, std::ios::binary) << "";
    run();
    check(left.text().empty() && right.text().empty() && status->message()->source.starts_with("Changed rows: 0"),
          "empty selections should clear both panes");
    {
        std::ofstream l(a), r(b);
        for (int i = 0; i < 1000; ++i) {
            l << "log example " << i << " value A\n";
            r << "log example " << i << (i % 10 ? " value A\n" : " value B\n");
        }
    }
    check(run() < 50, "comparison should batch UI posts across both panes");
    check(left.lineCount() == 1000 && right.lineCount() == 1000 &&
          left.line(990) == "log example 990 value A" && right.line(990) == "log example 990 value B" &&
          left.line(999) == right.line(999) && left.blockStyleAt({990, 22}).background &&
          status->message()->source.starts_with("Changed rows: 100"), "batched comparison lost text or styles");
    std::filesystem::remove(b);
    run();
    check(!status->message()->source.empty() && !status->message()->source.starts_with("Changed rows") &&
          !status->message()->source.starts_with("Reading"), "open error did not reach the status bar");
    std::filesystem::remove(a);
}

void checkEmbeddedEvents(const std::filesystem::path& examples) {
    using namespace flowgui;
    const auto path = (examples / "Components" / "GuestList.flowui").string();
    auto project = std::make_shared<FormProject>(FormProject::load(path, standardControls()));
    checkProject(*project, path, {});
    checkEmbeddedSlots(*project);
    auto imported = FormProject::blank();
    imported.import(*project);
    checkProject(imported, {}, {});
    project->forms.at("F2").find("Book")->name = "Confirm reservation";
    const auto events = embeddedEvents(*project, PluginForms{});
    check(events.at("Left.Book.Clicked").label == "Confirm reservation (Book)" &&
          events.at("Right.Book.Clicked").origin == "F2/Book", "a rename must preserve event identities");

    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> worker;
    auto view = makeProjectView(project, path, {}, queue.dispatcher(), &worker);
    auto& left = *view->children()[0]->children()[0];
    auto& right = *view->children()[1]->children()[0];
    auto& first = dynamic_cast<glw::Button&>(*left.children()[1]);
    auto& second = dynamic_cast<glw::Button&>(*right.children()[1]);
    auto& result = dynamic_cast<glw::Label&>(*view->children()[2]);
    const auto drain = [&] {
        check(worker.lock()->waitIdle(5000), "embedded form handlers timed out");
        while (!queue.empty()) queue.applyNext();
    };
    FormTestRoot ui;
    ui.root().setSize({640, 400});
    ui.mount(std::move(view));
    ui.root().layout();
    ui.root().setFocus(left.children()[0].get());
    ui.root().dispatch(glw::platform::TextInput{1, "Ada"});
    drain();
    check(result.text().source == "Ada", "the input value did not reach the receiving form");
    first.click();
    drain();
    check(first.text().source == "Reserved" && second.text().source == "Reserve" &&
          result.text().source == "First guest confirmed", "Sender must address the clicked copy only");
    check(dynamic_cast<glw::Label&>(*left.children()[2]).text().source == "Confirmed" &&
          dynamic_cast<glw::Label&>(*right.children()[2]).text().source == "Available",
          "the embedded form must still run its own handler");
    second.click();
    drain();
    check(result.text().source == "Second guest confirmed", "second copy did not dispatch its own handler");
    auto removed = *project;
    removed.forms.at("F2").remove("Book");
    check(!embeddedEvents(removed, PluginForms{}).contains("Left.Book.Clicked"), "deleted source still offered");
}

void checkWindowTargets() {
    using namespace flowgui;
    auto project = std::make_shared<FormProject>(FormProject::blank());
    const auto target = "form:" + project->add(Form::blank());
    auto& graph = project->logic.addEventGraph("Windows");
    const auto opened = graph.addNode("event:" + formKey(project->startup, "Form.Opened")).id;
    const auto open = [&] {
        auto& node = graph.addNode("form.open");
        node.defaults["Form"] = target;
        return node.id;
    };
    const auto first = open(), second = open();
    const auto send = graph.addNode("m:FormInstance.Send Message").id;
    graph.nodes.back().defaults["Message"] = "first";
    const auto close = graph.addNode("m:FormInstance.Close Instance").id;
    graph.nodes.back().defaults["Exit Code"] = 23;
    graph.connections = {{opened, "Then", first, "In"}, {first, "Opened", second, "In"},
        {second, "Opened", send, "In"}, {first, "Instance", send, "Target"},
        {send, "Then", close, "In"}, {first, "Instance", close, "Target"}};

    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> worker;
    std::vector<std::shared_ptr<FormInstance>> windows;
    std::vector<std::string> messages;
    int code = 0;
    auto view = makeProjectView(project, {}, {}, queue.dispatcher(), &worker);
    auto executor = worker.lock();
    executor->inspect([&](fg::Executor& current) {
        auto* host = static_cast<FormBindings*>(current.instance().userData());
        host->openForm = [&](std::string source, bool modal, FormBindings::Opened done) {
            auto instance = std::make_shared<FormInstance>();
            instance->name = source;
            instance->send = [&, index = windows.size()](std::string text) {
                messages.push_back(std::to_string(index) + text);
            };
            instance->close = [&, weak = std::weak_ptr(instance)](int result) {
                if (auto window = weak.lock()) window->open = false;
                code = result;
            };
            windows.push_back(instance);
            done(modal ? 1 : 0, {}, instance);
        };
    });
    executor->postEvent(formKey(project->startup, "Form.Opened"));
    check(executor->waitIdle(5000), "window test timed out");
    check(windows.size() == 2 && windows[0]->name == target && windows[1]->name == target &&
          !windows[0]->open && windows[1]->open && code == 23 && messages == std::vector<std::string>{"0first"},
          "sending a message and closing a particular window must not target the last one opened");
}

void checkPluginPackage(const std::string& directory) {
    using namespace flowgui;
    fg::Runtime script;
    check(script.loadPluginsFrom(directory) == 1 && script.registry().findNode("fn:Signal.Level") &&
          !script.registry().findNode("fn:Signal.Meter Text"), "Flow Script should load only the shared module");

    fg::Runtime gui;
    configureRuntime(gui, {}, directory);
    check(gui.registry().findNode("fn:Signal.Level") && gui.registry().findNode("fn:Signal.Meter Text"),
          "Form Logic must load both modules in dependency order");
    const PluginForms plugins(gui);
    const std::string key = "plugin:Signal/Meter.flowui";
    check(plugins.files().contains(key), "missing plugin palette entry");
    bool rejected = false;
    try { plugins.filename("plugin:Signal/../Meter.flowui"); }
    catch (const std::runtime_error&) { rejected = true; }
    check(rejected, "only discovered plugin controls can be used");
    auto host = Form::blank();
    host.root.items = {{.id = "Meter", .content = Control{"UserControl", fg::Json::parse(R"({"source":"plugin:Signal/Meter.flowui"})")}}};
    host.root.items.push_back({.id = "Report", .title = "Idle", .content = Control{"Label"}});
    {
        fg::extensions::Package provider{};
        provider.manifest.id = "demo.signal";
        provider.manifest.version = {1, 0, 0};
        provider.manifest.controls = {"controls/Meter.flowui"};
        const PluginForms managed(gui, {provider});
        auto app = FormProject::blank();
        auto page = host;
        page.find("Meter")->control()->properties.set("source", "plugin:demo.signal/Meter.flowui");
        const auto secondary = app.add(std::move(page));
        check(managed.providers(app).contains("demo.signal"), "secondary page must retain the control provider");
        app.logic.extensions = {{"demo.signal", "^1.0.0", "1.0.0", true}};
        app.forms.at(secondary).find("Meter")->control()->properties.set("custom", "retain me");
        app.save("Unresolved.flowui");
        auto unresolved = FormProject::load("Unresolved.flowui", standardControls());
        const PluginForms missing;
        fg::extensions::updateRequirements(unresolved.logic, gui.registry(), {provider}, missing.providers(unresolved), true);
        unresolved.forms.at(secondary).find("Report")->title = "Changed";
        unresolved.save("Unresolved.flowui");
        auto saved = FormProject::load("Unresolved.flowui", standardControls());
        const auto& properties = saved.forms.at(secondary).find("Meter")->control()->properties;
        check(properties["custom"].asString() == "retain me" && properties["source"].asString() == "plugin:demo.signal/Meter.flowui" &&
              saved.logic.extensions == app.logic.extensions && managed.providers(saved).contains("demo.signal"),
              "saving without the provider must preserve its control, properties and inferred requirement");
        app.erase(secondary);
        check(managed.providers(app).empty(), "deleted page retained a control provider");
    }
    auto& graph = host.logic.addEventGraph();
    const auto event = graph.addNode("event:Meter.Sample.Clicked").id;
    const auto report = graph.addNode("hostvar:Report").id;
    const auto set = graph.addNode("m:FormLabel.Set Text").id;
    graph.nodes.back().defaults["Text"] = "Read";
    graph.connections = {{event, "Then", set, "In"}, {report, "Value", set, "Target"}};
    checkForm(host, {}, directory);
    FormTestRoot ui;
    const auto& meter = plugins.preview(key);
    auto preview = formThumbnail(meter, meter.startup, &plugins);
    check(preview->children().size() == 2 && dynamic_cast<glw::Label&>(*preview->children()[1]).text().source == "Waiting",
          "plugin preview should build the form without running it");
    UiQueue queue;
    auto view = makeFormView(host, {}, directory, queue.dispatcher());
    auto& embedded = *view->children().front()->children().front();
    dynamic_cast<glw::Button&>(*embedded.children()[0]).click();
    queue.applyNext();
    queue.applyNext();
    check(dynamic_cast<glw::Label&>(*view->children()[1]).text().source == "Read",
          "the host form did not receive the plugin component event");
    check(dynamic_cast<glw::Label&>(*embedded.children()[1]).text().source == "75%",
          "a plugin form must be able to combine common and GUI-only nodes");
}

void checkDashboardControls() {
    using namespace flowgui;
    auto form = Form::blank();
    form.root.items = {
        {.id = "Date", .content = Control{"DateEdit", fg::Json::parse(R"({"year":2024,"month":2,"day":29})")}},
        {.id = "Time", .content = Control{"TimeEdit", fg::Json::parse(R"({"hour":23,"minute":59,"second":42})")}},
        {.id = "Color", .content = Control{"ColorPicker", fg::Json::parse(R"({"color":"#10408F"})")}},
        {.id = "Meter", .content = Control{"Gauge", fg::Json::parse(R"({"value":71,"unit":"%"})")}},
        {.id = "Trend", .content = Control{"Sparkline", fg::Json::parse(R"({"capacity":3,"values":[1,2,3,4]})")}},
        {.id = "Heat", .content = Control{"HeatMap", fg::Json::parse(R"({"categories":["A","B"],"values":[10,20,30]})")}},
        {.id = "Distribution", .content = Control{"Histogram", fg::Json::parse(R"({"series":[{"id":"Score","values":[1,3,5]}]})")}},
        {.id = "Points", .content = Control{"ScatterChart", fg::Json::parse(R"({"series":[{"id":"Speed","values":[8,17]}]})")}}
    };
    auto& graph = form.logic.addEventGraph();
    const auto changed = graph.addNode("event:Date.Date Changed").id;
    const auto target = graph.addNode("hostvar:Time").id;
    const auto set = graph.addNode("m:FormTimeEdit.Set Time").id;
    graph.nodes.back().defaults["Hour"] = 8;
    graph.nodes.back().defaults["Second"] = 0;
    const auto color = graph.addNode("event:Color.Color Changed").id;
    const auto meter = graph.addNode("hostvar:Meter").id;
    const auto gaugeValue = graph.addNode("m:FormGauge.Set Value").id;
    graph.nodes.back().defaults["Value"] = 86.0;
    graph.connections = {{changed, "Then", set, "In"}, {target, "Value", set, "Target"}, {changed, "Day", set, "Minute"},
                         {color, "Then", gaugeValue, "In"}, {meter, "Value", gaugeValue, "Target"}};
    form.save("Dashboard-roundtrip.flowui");
    auto restored = Form::load("Dashboard-roundtrip.flowui", standardControls());
    check(controls::dateEditDayLimit(*restored.find("Date")) == 29, "Designer must allow leap day");
    UiQueue queue;
    FormTestRoot ui;
    auto view = makeFormView(restored, {}, {}, queue.dispatcher());
    const auto& fields = view->children();
    auto& year = dynamic_cast<glw::SpinBox&>(*fields[0]->children()[0]);
    auto& day = dynamic_cast<glw::SpinBox&>(*fields[0]->children()[4]);
    auto& minute = dynamic_cast<glw::SpinBox&>(*fields[1]->children()[2]);
    auto& picker = dynamic_cast<glw::ColorPicker&>(*fields[2]);
    auto& gauge = dynamic_cast<glw::Gauge&>(*fields[3]);
    auto& trend = dynamic_cast<glw::Sparkline&>(*fields[4]);
    auto& heat = dynamic_cast<glw::HeatMap&>(*fields[5]);
    auto& histogram = dynamic_cast<glw::HistogramChart&>(*fields[6]);
    auto& scatter = dynamic_cast<glw::ScatterChart&>(*fields[7]);
    ui.root().setSize({650, 1100});
    ui.mount(std::move(view));
    ui.root().layout();
    check(day.value() == 29 && minute.value() == 59 && glw::colorHex(picker.color()) == "#10408F" && gauge.value() == 71, "dashboard editor defaults");
    year.field().focus();
    ui.root().dispatch(glw::platform::KeyChanged{1, glw::platform::Key::Down, {}, true, false});
    queue.applyNext();
    check(year.value() == 2023 && day.value() == 28 && minute.value() == 28, "leap-day correction and time assignment");
    const auto choose = [&](std::size_t button) {
        picker.click();
        auto& dialog = dynamic_cast<glw::Dialog&>(*ui.popup().content());
        auto& editor = *dialog.children()[1];
        const auto at = editor.mapToRoot({104, 106});
        for (bool down : {true, false})
            ui.popup().dispatch(glw::platform::MouseButtonChanged{1, glw::platform::MouseButton::Left, down, 1, at});
        dialog.close(button);
    };
    choose(1);
    check(glw::colorHex(picker.color()) == "#10408F" && gauge.value() == 71, "cancel leaves the form unchanged");
    choose(0);
    queue.applyNext();
    check(gauge.value() == 86 && glw::colorHex(picker.color()) == "#8F8F8F", "accepting a color triggers dashboard logic");
    picker.setColor(*glw::colorFromHex("#CC4411"));
    check(!queue.applyWithin(std::chrono::milliseconds(80)), "repeated Gauge assignments should not post a redundant update");
    check(trend.data().size() == 3 && trend.last() == 4, "sparkline keeps its latest samples");
    check(heat.rowCount() == 2 && heat.columnCount() == 2 && heat.value(1, 0) == 30, "heat map accepts a partial final column");
    check(histogram.series().size() == 1 && histogram.series()[0]->mean() == 3, "histogram loads series");
    check(scatter.series().size() == 1 && scatter.series()[0]->y(1) == 17, "scatter loads points");
    glw::paint::DrawList draw;
    ui.root().paint(draw);
}

void checkLegacyProjectActions() {
    using namespace flowgui;
    // Two independently authored forms used the same local ID before application actions.
    std::ofstream("OldActions.flowui") << R"({
        "format":"flowgraph-project","version":2,"startup":"F1","nextId":3,
        "logic":{"format":"flowgraph","version":1,"name":"Legacy","graphs":[{
            "name":"Open","kind":"event","nodes":[
                {"id":1,"def":"event:Action.Open.Triggered"},
                {"id":2,"def":"event:Action.F2/Open.Triggered"},
                {"id":3,"def":"hostvar:Action.F2/Open"}],"connections":[]}]},
        "forms":[
          {"format":"flowgraph-form","version":3,"id":"F1","name":"Main",
           "actions":[{"id":"Open","settings":{"text":"Open file"}}],
           "layout":{"kind":"vertical","items":[]}},
          {"format":"flowgraph-form","version":3,"id":"F2","name":"Tools",
           "actions":[{"id":"Open","settings":{"text":"Open folder"}}],
           "layout":{"kind":"vertical","items":[{"id":"Bar","type":"ToolBar",
                "properties":{"menus":[{"id":"open","action":"Open"}],"contextActions":["Open"]}}]}}
        ]})";
    auto model = FormProject::load("OldActions.flowui", standardControls());
    const auto& nodes = model.logic.graphs.front().nodes;
    check(model.actions.size() == 2 && model.forms.at("F2").usesAction("Open_2") && !model.forms.at("F2").usesAction("Open") &&
          nodes[0].def == "event:Action.Open.Triggered" && nodes[1].def == "event:Action.Open_2.Triggered" &&
          nodes[2].def == "hostvar:Action.Open_2", "legacy actions must keep their UI references and independent handlers");
    checkProject(model, {}, {});
}

void checkProjectActions() {
    using namespace flowgui;
    auto model = FormProject::blank();
    model.actions.push_back({"Save", fg::Json::parse(
        R"({"text":"&Save","shortcut":"Ctrl+S","tooltip":"Save changes","checkable":true})")});
    auto child = Form::blank();
    child.logic.name = "Tools";
    child.root.items = {{.id = "Bar", .content = Control{"ToolBar",
        fg::Json::parse(R"({"menus":[{"id":"button","action":"Save"}]})")}}};
    const auto second = model.add(std::move(child));
    auto& main = model.forms.at(model.startup);
    main.root.items = {
        {.id = "Menu", .content = Control{"MenuBar", fg::Json::parse(
            R"({"titleBar":false,"menus":[{"text":"File","items":[{"id":"save","action":"Save"}]}]})")}},
        {.id = "Nested", .content = Control{"UserControl"}},
        {.id = "Report", .title = "Ready", .content = Control{"Label", fg::Json::parse(R"({"contextActions":["Save"]})")}}
    };
    main.find("Nested")->control()->properties.set("source", "form:" + second);
    auto& graph = model.logic.addEventGraph();
    const auto event = graph.addNode("event:Action.Save.Triggered").id;
    const auto target = graph.addNode("hostvar:Action.Save").id;
    const auto rename = graph.addNode("m:FormAction.Set Text").id;
    graph.nodes.back().defaults["Text"] = "Saved";
    const auto hide = graph.addNode("m:FormAction.Set Visible").id;
    graph.nodes.back().defaults["Visible"] = false;
    graph.connections = {{event, "Then", rename, "In"}, {target, "Value", rename, "Target"},
                         {rename, "Then", hide, "In"}, {target, "Value", hide, "Target"}};
    model.save("ProjectActions.flowui");
    auto restored = std::make_shared<FormProject>(FormProject::load("ProjectActions.flowui", standardControls()));
    check(restored->actions.size() == 1 && restored->forms.at(second).actions.empty() &&
          restored->actions.front().displayName() == "Save", "the application owns one action definition");
    UiQueue queue;
    FormTestRoot ui;
    auto view = makeProjectView(restored, {}, {}, queue.dispatcher());
    auto& menu = dynamic_cast<glw::MenuBar&>(*view->children()[0]);
    auto& tools = dynamic_cast<glw::ToolBar&>(*view->children()[1]->children()[0]->children()[0]);
    const auto action = menu.menus().front().items.front().action;
    auto button = std::ranges::find_if(tools.children(), [&](const auto& child) {
        auto* tool = dynamic_cast<glw::ToolButton*>(child.get());
        return tool && tool->action() == action;
    });
    check(button != tools.children().end() && (*button)->toolTip() && action->toolTip().source == "Save changes",
          "a toolbar in another form shares the menu action and its tooltip");
    ui.root().setSize({820, 480});
    ui.mount(std::move(view));
    ui.root().layout();
    const auto press = [&] {
        ui.root().dispatch(glw::platform::KeyChanged{1, glw::platform::Key::S, glw::platform::KeyModifiers::Control, true, false});
    };
    press();
    queue.applyNext();
    queue.applyNext();
    check(action->checked() && action->text().source == "Saved" && !action->visible() && !(*button)->visible(),
          "one shortcut must invoke the application handler exactly once and update every presentation");
    press();
    check(action->checked() && queue.empty(), "a hidden action must ignore shortcuts");

    auto imported = FormProject::blank();
    imported.actions.push_back({"Save", fg::Json::parse(R"({"text":"Existing"})")});
    auto key = imported.import(restored->subset(model.startup));
    check(imported.actions.size() == 2 && imported.forms.at(key).usesAction("Save_2") &&
          !imported.forms.at(key).usesAction("Save") && imported.logic.graphs.front().nodes.front().def == "event:Action.Save_2.Triggered",
          "import must remap colliding actions without connecting unrelated handlers");
    checkProject(imported, {}, {});
    imported.actions.front().settings.set("shortcut", "ctrl + s");
    bool refused = false;
    try { imported.validate(); } catch (const std::runtime_error&) { refused = true; }
    check(refused, "a project must reject equivalent shortcut spellings");
}

void checkDesktopControls() {
    using namespace flowgui;
    Form form = Form::blank();
    form.actions.push_back({"Toggle", fg::Json::parse(R"({"text":"Details","checkable":true})")});
    FormLayout stack{.kind = LayoutKind::Tabs, .showTabs = false};
    stack.items = {{.id = "Overview", .content = FormLayout{.kind = LayoutKind::Vertical}},
                   {.id = "Details", .content = FormLayout{.kind = LayoutKind::Overlay}}};
    stack.items[1].layout()->items = {{.id = "Card", .title = "Card", .content = FormLayout{.kind = LayoutKind::Vertical, .groupBox = true}}};
    FormLayout split{.kind = LayoutKind::Splitter};
    split.items = {{.id = "LeftPane", .content = FormLayout{.kind = LayoutKind::Vertical}},
                   {.id = "RightPane", .content = FormLayout{.kind = LayoutKind::Vertical}}};
    split.items[0].placement.stretch = 1;
    split.items[1].placement.stretch = 3;
    split.items[0].layout()->items = {{.id = "Search", .content = Control{"SearchField",
        fg::Json::parse(R"({"text":"Find me","contextActions":["Toggle"]})")}}};
    split.items[1].layout()->items = {{.id = "Pages", .content = std::move(stack)}};
    form.root.items = {
        {.id = "MainMenu", .content = Control{"MenuBar", fg::Json::parse(R"({"titleBar":false,"menus":[{"text":"View","items":[{"id":"details","action":"Toggle"}]}]})")}},
        {.id = "Tools", .content = Control{"ToolBar", fg::Json::parse(R"({"menus":[{"id":"toggle","action":"Toggle"}]})")}},
        {.id = "Split", .content = std::move(split)},
        {.id = "Footer", .title = "Ready", .content = Control{"StatusBar"}}
    };
    check(!form.add({.id = "Invalid", .content = Control{"Label"}}, {.container = "Split"}), "split panes need content layouts");
    auto& graph = form.logic.addEventGraph();
    const auto triggered = graph.addNode("event:Action.Toggle.Triggered").id;
    const auto pages = graph.addNode("hostvar:Pages").id;
    const auto activate = graph.addNode("m:FormStackedWidget.Set Active Page").id;
    graph.nodes.back().defaults["Key"] = "Details";
    const auto input = graph.addNode("event:Search.Text Changed").id;
    const auto footer = graph.addNode("hostvar:Footer").id;
    const auto message = graph.addNode("m:FormStatusBar.Show Message").id;
    graph.nodes.back().defaults["Text"] = "Cleared";
    const auto resized = graph.addNode("event:Split.Resized").id;
    const auto notify = graph.addNode("form.notification").id;
    graph.nodes.back().defaults["Message"] = "Panes resized";
    graph.connections = {{triggered, "Then", activate, "In"}, {pages, "Value", activate, "Target"},
                         {input, "Then", message, "In"}, {footer, "Value", message, "Target"}, {resized, "Then", notify, "In"}};
    form.save("Desktop-roundtrip.flowui");
    auto restored = Form::load("Desktop-roundtrip.flowui", standardControls());
    check(restored.find("Search")->control()->type == "LineEdit" && restored.find("Search")->control()->properties["search"].asBool(),
          "legacy SearchField must use Line Edit's search mode");
    check(restored.usesAction("Toggle") && restored.layout("Card")->groupBox, "restore actions and group boxes");
    checkForm(restored, {}, {});
    UiQueue queue;
    FormTestRoot ui;
    auto view = makeFormView(restored, {}, {}, queue.dispatcher());
    auto& menu = dynamic_cast<glw::MenuBar&>(*view->children()[0]);
    auto& tools = dynamic_cast<glw::ToolBar&>(*view->children()[1]);
    auto& panes = dynamic_cast<FormSplitter&>(*view->children()[2]);
    auto& search = dynamic_cast<glw::SearchField&>(*panes.children()[0]->children().front());
    auto& deck = dynamic_cast<FormTabView&>(*panes.children()[1]->children().front());
    auto& status = dynamic_cast<glw::StatusBar&>(*view->children()[3]);
    ui.root().setSize({800, 480});
    ui.mount(std::move(view));
    ui.root().layout();
    check(deck.activeKey() == "Overview" && !deck.tabBarVisible() && !deck.content(1)->visible(), "stack shows only the initial page");
    const auto action = menu.menus().front().items.front().action;
    auto button = std::ranges::find_if(tools.children(), [&](const auto& child) {
        auto* tool = dynamic_cast<glw::ToolButton*>(child.get());
        return tool && tool->action() == action;
    });
    check(button != tools.children().end(), "menu and toolbar must share a live action");
    action->trigger();
    queue.applyNext();
    check(action->checked() && deck.activeKey() == "Details" && !deck.content(0)->visible(), "shared action must switch pages");
    search.clear();
    queue.applyNext();
    check(status.message() && status.message()->source == "Cleared", "clearing the search must run the handler");
    ui.root().layout();
    check(panes.handles().size() == 1 && panes.children()[1]->size().width > 2.9f * panes.children()[0]->size().width,
          "splitter must start with authored proportions");
    auto point = panes.mapToRoot(panes.handles().front().center());
    ui.root().dispatch(glw::platform::MouseButtonChanged{1, glw::platform::MouseButton::Left, true, 1, point});
    point.x += 85;
    ui.root().dispatch(glw::platform::MouseMoved{1, point});
    ui.root().dispatch(glw::platform::MouseButtonChanged{1, glw::platform::MouseButton::Left, false, 1, point});
    queue.applyNext();
    check(panes.weights()[0] > 30, "splitter drag must change pane proportions");
    glw::paint::DrawList draw;
    ui.root().paint(draw);
    panes.equalize();
    check(panes.weights()[0] == 50, "equalize pane sizes");
}

void checkInitialText() {
    using namespace flowgui;
    auto form = Form::blank();
    form.root.items = {{.id = "Notes", .content = Control{"TextEdit"}}};
    auto& control = *form.find("Notes")->control();
    auto& properties = control.properties;
    glw::TextEdit draft;
    draft.setText("😀 آ\r\nHi!");
    const fg::Font face{24, true, true, true, false};
    glw::TextBlockStyle style{.foreground = glw::Color{1, 0, 0}, .background = glw::Color{0, 0, 1, .5f}};
    setBlockFont(style, face);
    draft.setBlockStyle({{0, 5}, {1, 2}}, style);
    storeInitialText(properties, draft);
    const auto& span = properties["textStyles"].items().front();
    check(span["start"].asInt() == 2 && span["length"].asInt() == 4, "initial style offsets must count code points");
    const auto restored = Form::fromJson(form.toJson(), standardControls());
    FormTestRoot ui;
    ui.root().setSize({500, 300});
    UiQueue queue;
    auto view = makeFormView(restored, {}, {}, queue.dispatcher());
    auto& notes = dynamic_cast<glw::TextEdit&>(*view->children().front());
    ui.mount(std::move(view));
    ui.root().layout();
    const auto saved = notes.blockStyleAt({0, 5});
    check(!notes.canUndo() && notes.text() == draft.text() && blockFont(saved) == face &&
          saved.foreground == style.foreground && saved.background && saved.background->a > .49f &&
          saved.background->a < .51f && notes.blockStyleAt({1, 1}) == saved &&
          notes.blockStyleAt({1, 2}) == glw::TextBlockStyle{}, "initial text lost inline styles at runtime");
    notes.replace({{}, {}}, "x");
    storeInitialText(properties, notes);
    check(properties["textStyles"].items().front()["start"].asInt() == 3, "editing did not move the initial style");
    glw::TextEdit preview;
    loadInitialText(preview, properties);
    check(preview.text() == notes.text() && blockFont(preview.blockStyleAt({0, 6})) == face, "reopening the editor lost the font");
    preview.replace({{}, {}}, "x");
    preview.select({0, 0}, {0, 1});
    properties.set("lineSpacing", 1.25);
    properties.set("letterSpacing", 1.75);
    applyInitialTextPlacement(preview, properties);
    check(preview.letterSpacing() == 1.75f, "initial text did not pick up letter spacing");
    check(preview.lineSpacing() == 1.25f && preview.text(preview.selection()) == "x" && preview.canUndo(),
          "changing spacing in Details reset the editor selection or undo history");
    preview.undo();
    check(preview.text() == notes.text() && preview.lineSpacing() == 1.25f, "undo affected the spacing setting");
#ifdef FLOWGUI_TEST_DESIGNER
    for (bool apply : {false, true}) {
        FormTestRoot host;
        host.root().setSize({700, 500});
        host.mount(std::make_unique<glw::Widget>());
        bool accepted = false;
        showInitialTextEditor(*host.root().content(), control, [&](const glw::TextEdit& edited) {
            accepted = true;
            storeInitialText(properties, edited);
        }, {{1, 0}, {1, 1}});
        auto& dialog = dynamic_cast<glw::Dialog&>(*host.popup().content());
        auto& editor = dynamic_cast<glw::TextEdit&>(*host.popup().focusWidget());
        check(editor.text() == notes.text() && blockFont(editor.blockStyleAt({1, 0})) == face,
              "format dialog did not open the saved document");
        check(editor.text(editor.selection()) == "H", "format dialog dropped the Details selection");
        const auto clear = [&](auto& self, glw::Widget& parent) -> bool {
            if (auto* b = dynamic_cast<glw::Button*>(&parent); b && b->text().source == "Clear formatting") {
                b->click();
                return true;
            }
            for (const auto& child : parent.children()) if (self(self, *child)) return true;
            return false;
        };
        check(clear(clear, dialog) && editor.blockStyleAt({1, 0}) == glw::TextBlockStyle{} &&
              editor.blockStyleAt({1, 1}).underline, "clear formatting affected unselected text");
        dialog.close(apply ? 0u : 1u);
        host.popup().windowClosing();
        loadInitialText(preview, properties);
        check(accepted == apply && preview.blockStyleAt({1, 0}).underline != apply, "apply or cancel lost the draft");
    }
#endif
    preview.setText("plain");
    storeInitialText(properties, preview);
    check(!properties.has("textStyles"), "plain document retained stale styles");
}

void checkTextBlocks() {
    using namespace flowgui;
    auto form = Form::blank();
    form.root.items = {{.id = "Notes", .content = Control{"TextEdit", fg::Json::parse(R"({"wrap":true})")}}};
    auto& graph = form.logic.addEventGraph();
    const auto opened = graph.addNode("event:Form.Opened").id;
    const auto target = graph.addNode("hostvar:Notes").id;
    const auto ink = graph.addNode("fn:Graphics.Make Color").id;
    graph.nodes.back().defaults["Green"] = 180;
    const auto bg = graph.addNode("fn:Graphics.Make Color").id;
    graph.nodes.back().defaults["Blue"] = 200;
    graph.nodes.back().defaults["Alpha"] = 128;
    const auto format = graph.addNode("fn:UI.Make Text Style").id;
    graph.nodes.back().defaults = {{"Size", 30.}, {"Underline", true}};
    const auto first = graph.addNode("m:FormTextEdit.Append Text Block").id;
    graph.nodes.back().defaults["Text"] = "Prefix ";
    const auto second = graph.addNode("m:FormTextEdit.Append Text Block").id;
    graph.nodes.back().defaults["Text"] = "سلام FlowGraph mixed text wraps across several rows.";
    graph.connections = {{opened, "Then", first, "In"}, {target, "Value", first, "Target"},
        {first, "Then", second, "In"}, {target, "Value", second, "Target"}, {format, "Style", second, "Style"},
        {ink, "Color", format, "Foreground"}, {bg, "Color", format, "Background"}};
    UiQueue queue;
    FormTestRoot ui;
    auto view = makeFormView(form, {}, {}, queue.dispatcher());
    auto& notes = dynamic_cast<glw::TextEdit&>(*view->children()[0]);
    ui.root().setSize({260, 420});
    ui.mount(std::move(view));
    ui.root().layout();
    queue.applyNext(); // Form.Opened
    queue.applyNext();
    queue.applyNext();
    ui.root().layout();
    check(notes.wrap() && notes.lineCount() == 1 && notes.line(0).starts_with("Prefix سلام"), "inline block added a line");
    auto style = notes.blockStyleAt({0, 7});
    check(style.foreground && style.background && style.foreground->g > .7f && style.background->b > .78f &&
          style.background->a > .49f && style.background->a < .51f && style.size == 30 && style.underline &&
          notes.blockStyleAt({0, 6}) == glw::TextBlockStyle{}, "inline format or alpha lost");
    const auto end = glw::TextPosition{0, notes.line(0).size()};
    const float y = notes.pointOf(end).y;
    glw::paint::DrawList list;
    ui.root().paint(list);
    ui.root().setSize({1300, 420});
    ui.root().layout();
    check(notes.pointOf(end).y < y && notes.lineCount() == 1, "reflow did not preserve the paragraph");

    // Both an explicitly full batch and a final, incomplete batch must reach
    // the UI in a single turn, including styles and UTF-8 text.
    for (int size : {0, 2, 128}) {
        for (auto& node : graph.nodes)
            if (node.def == "m:FormTextEdit.Append Text Block") node.defaults["Batch Size"] = size;
        UiQueue pending;
        FormTestRoot host;
        auto batched = makeFormView(form, {}, {}, pending.dispatcher());
        auto& copy = dynamic_cast<glw::TextEdit&>(*batched->children()[0]);
        host.root().setSize({260, 420});
        host.mount(std::move(batched));
        host.root().layout();
        pending.applyNext(); // Form.Opened
        pending.applyNext(); // Both appends
        check(copy.text() == notes.text() && copy.blockStyleAt({0, 7}).background == style.background,
              "batch did not preserve text and formatting on event completion");
    }

    const auto original = notes.text();
    notes.select({0, 6}, {0, 7 + std::string_view("سلام").size()});
    notes.copy();
    check(ui.clipboardText() == " سلام", "clipboard must expose plain UTF-8 text");
    notes.select(end, end);
    notes.paste();
    check(notes.text() == original + " سلام" && notes.blockStyleAt(end) == glw::TextBlockStyle{} &&
          notes.blockStyleAt({0, end.column + 1}) == style, "paste lost the inline style supplied by Logic");
    notes.undo();
    check(notes.text() == original, "undo failed to restore the original form text");

    std::int64_t line = -1, column = -1;
    auto widget = findControl(standardControls(), "TextEdit").create(form.root.items[0],
        [&](std::string_view event, std::vector<fg::Value> args) {
            if (event == "Caret Changed") { line = args.at(0).toInt(); column = args.at(1).toInt(); }
        });
    auto& edit = dynamic_cast<glw::TextEdit&>(*widget);
    edit.setText("Hello\nآ😀x");
    edit.select({1, 0}, {1, 6});
    check(line == 1 && column == 2, "caret column must count Unicode code points");
}

void checkTextRangeStyle() {
    using namespace flowgui;
    auto form = Form::blank();
    form.root.items = {{.id = "Editor", .content = Control{"TextEdit", fg::Json::parse(R"({"wrap":true})")}}};
    auto& graph = form.logic.addEventGraph();
    auto previous = graph.addNode("event:Form.Opened").id;
    const auto editor = graph.addNode("hostvar:Editor").id;
    const auto style = graph.addNode("fn:UI.Text Style").id;
    graph.nodes.back().defaults["Font"] = "18, Underline";
    auto command = [&](const char* name, std::map<std::string, fg::Value> args, bool styled = false) {
        const auto id = graph.addNode(std::string("m:FormTextEdit.") + name).id;
        graph.nodes.back().defaults = std::move(args);
        graph.connections.insert(graph.connections.end(), {{previous, "Then", id, "In"}, {editor, "Value", id, "Target"}});
        if (styled) graph.connections.push_back({style, "Style", id, "Style"});
        previous = id;
    };
    const std::string text = "آ😀\nبZ!";
    command("Append Text Block", {{"Text", text}, {"Batch Size", 0}});
    command("Set Selection", {{"Start", 5}, {"Length", 1}});
    command("Set Selection Style", {}, true); // Original selection-only graphs
    command("Set Selection Style", {{"Start", 1}, {"Length", 3}}, true);
    command("Set Selection Style", {{"Start", 3}, {"Length", 1}});
    command("Set Selection Style", {{"Start", 4}}, true);
    command("Set Selection Style", {{"Start", 0}, {"Length", 0}}, true);
    command("Set Selection Style", {{"Start", 999}}, true);

    UiQueue queue;
    FormTestRoot ui;
    auto view = makeFormView(form, {}, {}, queue.dispatcher());
    auto& edit = dynamic_cast<glw::TextEdit&>(*view->children()[0]);
    ui.root().setSize({360, 240});
    ui.mount(std::move(view));
    ui.root().layout();
    queue.applyNext(); // Form.Opened
    queue.applyNext(); // Batched text
    queue.applyNext(); // Selection
    const auto caret = edit.caret();
    queue.applyNext();
    check(edit.blockStyleAt({1, 3}).underline && !edit.blockStyleAt({1, 2}).underline,
          "selection-only graphs must still style the selected characters");
    queue.applyNext();
    check(!edit.blockStyleAt({0, 0}).underline && edit.blockStyleAt({0, 2}).underline &&
          edit.blockStyleAt({1, 0}).underline && !edit.blockStyleAt({1, 2}).underline,
          "range style must count the emoji and newline as one code point each");
    queue.applyNext();
    check(!edit.blockStyleAt({1, 0}).underline && edit.blockStyleAt({0, 2}).underline,
          "clearing part of a range lost adjacent formatting");
    queue.applyNext();
    queue.applyNext();
    queue.applyNext();
    check(edit.blockStyleAt({1, 2}).underline && !edit.blockStyleAt({0, 0}).underline &&
          edit.caret() == caret && edit.text(edit.selection()) == "!" && edit.text() == text,
          "range styling altered the selection, caret or document");
    edit.undo();
    check(!edit.blockStyleAt({1, 2}).underline && edit.blockStyleAt({1, 3}).underline,
          "empty and out-of-bounds ranges must not create undo records");
    edit.redo();
    check(edit.blockStyleAt({1, 2}).underline && edit.text(edit.selection()) == "!", "range style redo failed");
}

void checkTextPlacement() {
    using namespace flowgui;
    using A = glw::text::TextAlignment;
    using D = glw::text::TextDirection;
    using V = glw::text::VerticalAlignment;
    for (const std::string mode : {"Label", "Button", "LineEdit", "Search", "TextEdit"}) {
        const std::string type = mode == "Search" ? "LineEdit" : mode;
        auto form = Form::blank();
        form.root.items = {{.id = "Field", .title = "Title", .content = Control{type}}};
        auto& properties = form.root.items.front().control()->properties;
        if (mode == "Search") properties.set("search", true);
        const auto verify = [&](glw::Widget& widget, A alignment, std::optional<D> direction, V vertical, float spacing = 0) {
            const auto matches = [&](const auto& text) {
                return text.textAlignment() == alignment && text.textDirection() == direction &&
                       text.verticalTextAlignment() == vertical && text.letterSpacing() == spacing;
            };
            if (mode == "Label") return matches(dynamic_cast<glw::Label&>(widget));
            if (mode == "Button") return matches(dynamic_cast<glw::Button&>(widget).label());
            if (mode == "TextEdit") return matches(dynamic_cast<glw::TextEdit&>(widget));
            if (mode == "Search") return matches(dynamic_cast<glw::SearchField&>(widget).field());
            return matches(dynamic_cast<glw::LineEdit&>(widget));
        };
        auto original = findControl(standardControls(), type).create(form.root.items.front(), {});
        check(verify(*original, mode == "Button" ? A::Center : A::Start, {}, mode == "TextEdit" ? V::Top : V::Center),
              "legacy text placement changed");
        if (mode == "Search") {
            FormTestRoot ui;
            ui.root().setSize({480, 90});
            original->setAlignment(glw::Alignment::Stretch, glw::Alignment::Stretch);
            auto& search = dynamic_cast<glw::SearchField&>(*original);
            ui.mount(std::move(original));
            ui.root().layout();
            check(search.size().height == 90 && search.field().size().height == search.size().height,
                  "search field did not use the available height for vertical alignment");
        }
        properties.set("textAlignment", 1);
        properties.set("verticalTextAlignment", 2);
        properties.set("letterSpacing", 2.5);
        properties.set("textDirection", 1);
        auto& graph = form.logic.addEventGraph();
        const auto target = graph.addNode("hostvar:Field").id;
        const auto opened = graph.addNode("event:Form.Opened").id;
        const auto align = graph.addNode("m:Form" + type + ".Set Text Alignment").id;
        graph.nodes.back().defaults["Alignment"] = static_cast<std::int64_t>(A::End);
        if (mode != "Label") graph.nodes.back().defaults["Vertical"] = 1;
        const auto direction = graph.addNode("m:Form" + type + ".Set Text Direction").id;
        graph.nodes.back().defaults["Direction"] = 3;
        const auto tracking = graph.addNode("m:Form" + type + ".Set Letter Spacing").id;
        graph.nodes.back().defaults["Spacing"] = -.5;
        graph.connections = {{opened, "Then", align, "In"}, {target, "Value", align, "Target"},
                             {align, "Then", direction, "In"}, {target, "Value", direction, "Target"},
                             {direction, "Then", tracking, "In"}, {target, "Value", tracking, "Target"}};
        auto loaded = Form::fromJson(form.toJson(), standardControls());
        UiQueue queue;
        std::weak_ptr<fg::AsyncExecutor> worker;
        auto view = makeFormView(loaded, {}, {}, queue.dispatcher(), &worker);
        auto& field = *view->children().front();
        check(verify(field, A::Center, D::Auto, V::Bottom, 2.5f), "saved text placement did not reach the control");
        worker.lock()->postEvent("Form.Opened");
        queue.applyNext();
        queue.applyNext();
        queue.applyNext();
        check(verify(field, A::End, D::RightToLeft, mode == "Label" ? V::Bottom : V::Top, -.5f), "Logic failed to update text placement");
    }
}

void checkTextOverflow() {
    using namespace flowgui;
    for (const std::string type : {"Label", "Button"}) {
        const auto& control = findControl(standardControls(), type);
        const auto caption = [&](glw::Widget& view) -> glw::Label& {
            if (type == "Button") return dynamic_cast<glw::Button&>(view).label();
            return dynamic_cast<glw::Label&>(view);
        };
        auto form = Form::blank();
        form.root.items = {{.id = "Field", .title = "Title", .content = Control{type}}};
        auto& item = form.root.items.front();
        auto& props = item.control()->properties;
        auto original = control.create(item, {});
        check(!caption(*original).wrap() && !caption(*original).elide(), "caption overflow changed on an existing form");
        if (type == "Label") {
            props.set("elide", true);
            check(caption(*control.create(item, {})).elide(), "old label lost its elide flag");
            props.set("wrap", true);
            check(caption(*control.create(item, {})).wrap(), "old label lost its wrap flag");
        }
        props.set("textOverflow", 2);
        props.set("maxLines", 3);
        auto& graph = form.logic.addEventGraph();
        const auto target = graph.addNode("hostvar:Field").id;
        auto previous = graph.addNode("event:Form.Opened").id;
        const auto command = [&](const std::string& name, std::map<std::string, fg::Value> args) {
            const auto next = graph.addNode("m:Form" + type + "." + name).id;
            graph.nodes.back().defaults = std::move(args);
            graph.connections.insert(graph.connections.end(), {{previous, "Then", next, "In"}, {target, "Value", next, "Target"}});
            previous = next;
        };
        command("Set Text Overflow", {{"Mode", 1}});
        command("Set Text Overflow", {{"Mode", 0}});
        command("Set Text Overflow", {{"Mode", 2}, {"Max Lines", 2}});
        command("Set Text Overflow", {{"Mode", 2}});
        if (type == "Label") {
            command("Set Wrap Text", {{"Wrap", false}});
            command("Set Elide", {{"Elide", false}});
        }
        auto loaded = Form::fromJson(form.toJson(), standardControls());
        UiQueue queue;
        std::weak_ptr<fg::AsyncExecutor> worker;
        auto view = makeFormView(loaded, {}, {}, queue.dispatcher(), &worker);
        auto& label = caption(*view->children().front());
        check(label.wrap() && label.maxLines() == 3, "saved line limit did not reach the caption");
        worker.lock()->postEvent("Form.Opened");
        queue.applyNext();
        check(!label.wrap() && label.elide() && !label.maxLines(), "ellipsis must switch back to one line");
        queue.applyNext();
        check(!label.wrap() && !label.elide(), "clip retained previous caption settings");
        queue.applyNext();
        check(label.wrap() && label.maxLines() == 2, "Logic did not apply the wrapped line limit");
        queue.applyNext();
        check(label.wrap() && !label.maxLines(), "disconnected Max Lines should allow unlimited rows");
        if (type == "Label") {
            queue.applyNext();
            queue.applyNext();
            check(!label.wrap() && !label.elide(), "legacy caption nodes stopped working");
        }
    }
}

void checkLineSpacing() {
    using namespace flowgui;
    for (const std::string type : {"Label", "Button", "TextEdit"}) {
        const auto& control = findControl(standardControls(), type);
        const auto& fields = control.properties;
        check(std::any_of(fields.begin(), fields.end(), [](const auto& field) {
            return std::string_view(field.key) == "lineSpacing" && field.advanced && field.initial.asFloat() == 1 && field.step == .1;
        }), "line spacing must be an advanced option with the natural height as default");
        auto form = Form::blank();
        form.root.items = {{.id = "Field", .title = "Title", .content = Control{type}}};
        const auto spacing = [&](glw::Widget& view) {
            if (type == "Label") return dynamic_cast<glw::Label&>(view).lineSpacing();
            if (type == "Button") return dynamic_cast<glw::Button&>(view).label().lineSpacing();
            return dynamic_cast<glw::TextEdit&>(view).lineSpacing();
        };
        auto& item = form.root.items.front();
        check(spacing(*control.create(item, {})) == 1, "line spacing changed on an existing form");
        item.control()->properties.set("lineSpacing", 1.5);
        auto& graph = form.logic.addEventGraph();
        const auto target = graph.addNode("hostvar:Field").id;
        auto previous = graph.addNode("event:Form.Opened").id;
        for (const double value : {2.0, 10.0, 0.0}) {
            const auto next = graph.addNode("m:Form" + type + ".Set Line Spacing").id;
            if (value) graph.nodes.back().defaults["Multiplier"] = value;
            graph.connections.insert(graph.connections.end(), {{previous, "Then", next, "In"}, {target, "Value", next, "Target"}});
            previous = next;
        }
        auto loaded = Form::fromJson(form.toJson(), standardControls());
        UiQueue queue;
        std::weak_ptr<fg::AsyncExecutor> worker;
        auto view = makeFormView(loaded, {}, {}, queue.dispatcher(), &worker);
        auto& field = *view->children().front();
        check(spacing(field) == 1.5f, "line spacing did not survive the form round trip");
        worker.lock()->postEvent("Form.Opened");
        for (const float expected : {2.f, 4.f, 1.f}) {
            queue.applyNext();
            check(spacing(field) == expected, "Logic did not apply line spacing, clamp the multiplier or restore the default");
        }
    }
}

void checkTextSelection() {
    using namespace flowgui;
    for (const std::string mode : {"LineEdit", "Search", "TextEdit"}) {
        const bool multi = mode == "TextEdit";
        const std::string type = multi ? "TextEdit" : "LineEdit";
        auto properties = fg::Json::object();
        if (mode == "Search") properties.set("search", true);
        properties.set("text", multi ? "آ😀\nبZ" : "آ😀بZ");
        auto form = Form::blank();
        form.root.items = {{.id = "Editor", .content = Control{type, properties}},
                           {.id = "Readout", .content = Control{"Label"}}};
        auto& graph = form.logic.addEventGraph();
        const auto input = graph.addNode("hostvar:Editor").id;
        const auto output = graph.addNode("hostvar:Readout").id;
        auto previous = graph.addNode("event:Form.Opened").id;
        auto command = [&](const char* name, std::map<std::string, fg::Value> args = {}) {
            const auto id = graph.addNode("m:Form" + type + "." + name).id;
            graph.nodes.back().defaults = std::move(args);
            graph.connections.insert(graph.connections.end(), {{previous, "Then", id, "In"}, {input, "Value", id, "Target"}});
            previous = id;
            return id;
        };
        command("Set Selection", {{"Start", 1}, {"Length", multi ? 3 : 2}});
        const auto read = command("Get Selected Text");
        const auto report = graph.addNode("m:FormLabel.Set Text").id;
        graph.connections.insert(graph.connections.end(), {{read, "Then", report, "In"}, {read, "Result", report, "Text"},
                                                           {output, "Value", report, "Target"}});
        previous = report;
        command("Replace Selection", {{"Text", "x"}});
        if (multi) {
            command("Append Styled Line", {{"Text", "OK"}, {"Tone", 2}});
            command("Append Line", {{"Text", "Check"}, {"Tone", 3}});
            command("Scroll To End");
        }
        UiQueue queue;
        std::weak_ptr<fg::AsyncExecutor> worker;
        auto view = makeFormView(form, {}, {}, queue.dispatcher(), &worker);
        worker.lock()->postEvent("Form.Opened");
        for (int i = 0; i < (multi ? 7 : 4); ++i) queue.applyNext();
        check(dynamic_cast<glw::Label&>(*view->children()[1]).text().source == (multi ? "😀\nب" : "😀ب"),
              "selection offsets diverged from String.Substring");
        auto& field = *view->children()[0];
        if (multi) {
            auto& edit = dynamic_cast<glw::TextEdit&>(field);
            check(edit.text() == "آxZ\nOK\nCheck" && edit.lineTone(1) == glw::LineTone::Success &&
                  edit.lineTone(2) == glw::LineTone::Warning, "styled text edit failed");
        } else {
            auto& edit = mode == "Search" ? dynamic_cast<glw::SearchField&>(field).field() : dynamic_cast<glw::LineEdit&>(field);
            check(edit.text() == "آxZ", "single line selection replacement failed");
        }
    }
}

void checkControlLifetime() {
    using namespace flowgui;
    using namespace flowgui::controls;
    UiQueue queue;
    FormBindings form;
    auto widget = std::make_unique<glw::Widget>();
    ControlReference target(*widget, queue.dispatcher(), "old row");
    form.roots.push_back(target.binding());
    bool touched = false;
    target.update<glw::Widget>([&](auto&) { touched = true; });
    auto read = StackReference::Ui::invokeOnUi<int>(target, [](auto&) { return 42; });
    form.invalidateControls();
    widget.reset();
    queue.applyNext();
    queue.applyNext();
    check(!target.valid() && !touched, "queued write reached a retired widget");
    bool rejected = false;
    try { (void)read.get(); } catch (const fg::ScriptError&) { rejected = true; }
    check(rejected, "queued read of a retired widget did not report removal");

    glw::Widget host;
    StackReference stack(host, queue.dispatcher(), "rows");
    auto add = stack.append<StackReference>("Horizontal");
    queue.applyNext();
    auto row = add.get();
    auto addBar = row->append<TypedControlReference<glw::ProgressBar>>("ProgressBar");
    queue.applyNext();
    auto bar = addBar.get();
    auto remove = StackReference::remove(*row);
    bar->update<glw::ProgressBar>([&](auto&) { touched = true; });
    queue.applyNext();
    remove.get();
    queue.applyNext();
    check(host.children().empty() && !row->valid() && !bar->valid() && !touched, "subtree survived removal");
    rejected = false;
    try { bar->requireValid(); } catch (const fg::ScriptError&) { rejected = true; }
    check(rejected, "removed control still usable");
    auto invalid = StackReference::remove(stack);
    queue.applyNext();
    rejected = false;
    try { invalid.get(); } catch (const fg::ScriptError&) { rejected = true; }
    check(rejected && stack.valid(), "Logic removed a Designer control");
}

void checkPortableFonts(const std::filesystem::path& examples) {
    using namespace flowgui;
    std::ifstream source(examples.parent_path().parent_path() / "ThirdParty/GLWidgets/Library/Fonts/Vazirmatn-Regular.ttf",
                         std::ios::binary);
    auto bytes = std::make_shared<const std::string>(std::istreambuf_iterator<char>(source), std::istreambuf_iterator<char>());
    check(!bytes->empty(), "missing test font");
    const fg::Font chosen{22., true, false, false, false, "Portable-only.ttf", 0};
    auto form = Form::blank();
    form.root.items = {{.id = "Caption", .title = "Title", .content = Control{"Label"}},
                       {.id = "Action", .title = "Confirm", .content = Control{"Button"}}};
    for (auto& item : form.root.items) {
        auto& control = *item.control();
        storeControlFont(control.properties, chosen);
        control.fontData = std::make_shared<const std::string>(*bytes);
    }
    auto document = form.toJson();
    check(document["fonts"].size() == 1, "equal font files serialized more than once");
    const auto restored = Form::fromJson(document, standardControls());
    const auto& caption = *restored.find("Caption")->control();
    check(caption.fontData && *caption.fontData == *bytes &&
          caption.fontData == restored.find("Action")->control()->fontData &&
          controlFont(caption.properties) == chosen, "standalone form lost its embedded font");
    auto project = FormProject::blank();
    project.forms.at(project.startup).root = form.root;
    const auto second = project.add(form);
    auto& button = *project.forms.at(second).find("Action")->control();
    project.textStyles["Heading"] = button.styleSnapshot();
    button.inheritStyle("Heading");
    auto& body = project.forms.at(second).root.items.emplace_back(FormItem{.id = "Body", .content = Control{"TextEdit"}});
    glw::TextEdit initial;
    glw::TextBlockStyle range;
    setBlockFont(range, chosen, bytes);
    initial.setStyledText("Example", {{{{0, 0}, {0, 3}}, range}});
    storeInitialText(*body.control(), initial);
    project.save("PortableFont.flowui");
    std::ifstream input("PortableFont.flowui", std::ios::binary);
    const auto json = fg::Json::parse(std::string(std::istreambuf_iterator<char>(input), {}));
    check(json["fonts"].size() == 1 && !json["forms"].items().front().has("fonts"),
          "project did not share the embedded font table across forms");
    auto loaded = FormProject::load("PortableFont.flowui", standardControls());
    auto& main = loaded.forms.at(loaded.startup);
    auto& linked = *loaded.forms.at(second).find("Action");
    check(main.find("Caption")->control()->fontData == loaded.styled(linked).control()->fontData,
          "different forms loaded separate copies of the same font");
    auto& heading = loaded.textStyles.at("Heading");
    glw::TextEdit rangeEditor;
    loadInitialText(rangeEditor, *loaded.forms.at(second).find("Body")->control());
    const auto faceData = rangeEditor.blockStyleAt({0, 1}).face;
    check(faceData && faceData->data == heading.fontData && !rangeEditor.blockStyleAt({0, 5}).face,
          "inline font did not round-trip through the shared table");
    heading.properties.set("fontSize", 29.);
    check(controlFont(loaded.styled(linked).control()->properties).size == 29., "linked style update lost");
    linked.control()->properties.set("fontSize", 15.);
    check(controlFont(loaded.styled(linked).control()->properties).size == 15., "style clobbered local font");
    linked.control()->inheritStyle("Heading");
    check(controlFont(loaded.styled(linked).control()->properties).size == 29., "style reset failed");
    auto receiving = FormProject::blank();
    receiving.textStyles["Heading"] = {};
    auto otherId = receiving.import(loaded.subset(second));
    check(receiving.forms.at(otherId).find("Action")->control()->textStyle == "Heading 2", "style import collision");

    FormTestRoot ui;
    ui.root().setSize({480, 260});
    UiQueue queue;
    auto view = makeFormView(restored, {}, {}, queue.dispatcher());
    auto& label = *view->children().front();
    ui.mount(std::move(view));
    ui.root().layout();
    auto& fonts = ui.root().context().fonts;
    const auto spec = label.fontOverride();
    check(spec.data && spec.file == chosen.file && spec.bold, "font override lost bytes or style");
    const auto& face = fonts.resolve(spec);
    auto same = spec;
    same.data = bytes;
    same.file = "renamed.ttf";
    check(&face == &fonts.resolve(same) && &face != &fonts.defaultFont(), "embedded font cache used its filename");
    label.setFontSizeOverride(34);
    ui.root().styleChanged();
    glw::paint::DrawList list;
    ui.root().paint(list);
    check(label.fontOverride().data == spec.data, "font size change dropped embedded data");
    main.root.items.clear();
    check(!main.toJson().has("fonts"), "unused fonts remained in the saved document");
    auto rejects = [](const fg::Json& invalid) {
        try { (void)Form::fromJson(invalid, standardControls()); }
        catch (const std::exception&) { return true; }
        return false;
    };
    document["fonts"].items().clear();
    check(rejects(document), "missing embedded font reference was silently ignored");
    document["fonts"].push("YWJj");
    check(rejects(document), "invalid font data was silently ignored");
}

void checkControlTypography() {
    using namespace flowgui;
    auto form = Form::blank();
    form.root.items = {{.id = "Apply", .title = "Sample", .content = Control{"Button"}},
                       {.id = "Other", .title = "Sample", .content = Control{"Button"}},
                       {.id = "Footer", .title = "Ready", .content = Control{"StatusBar"}}};
    auto& props = form.root.items[0].control()->properties;
    props.set("textColor", "#FF0000");
    props.set("appearance", 1);
    const fg::Font custom{18.5, true, true, true, true, "family.ttc", 2};
    storeControlFont(props, custom);
    check(controlFont(props) == custom, "font picker lost a font attribute");
    storeControlFont(props, {});
    check(controlFont(props) == fg::Font{} && props["fontFile"].isNull() && props["textColor"].asString() == "#FF0000",
          "reset must restore inherited font without changing text color");
    const fg::Font chosen{24., true, true, false, false, {}, 0};
    storeControlFont(props, chosen);
    storeControlFont(form.find("Footer")->control()->properties, chosen);
    auto& g = form.logic.addEventGraph();
    const auto pressed = g.addNode("event:Apply.Clicked").id;
    const auto target = g.addNode("hostvar:Apply").id;
    const auto font = g.addNode("m:FormControl.Set Font").id;
    g.nodes.back().defaults["Font"] = "20, Underline";
    const auto size = g.addNode("m:FormControl.Set Font Size").id;
    g.nodes.back().defaults["Size"] = 36.;
    const auto color = g.addNode("m:FormControl.Set Text Color").id;
    g.nodes.back().defaults["Color"] = "#00FF00";
    g.connections = {{pressed, "Then", font, "In"}, {target, "Value", font, "Target"},
                     {font, "Then", size, "In"}, {target, "Value", size, "Target"},
                     {size, "Then", color, "In"}, {target, "Value", color, "Target"}};
    form.save("Typography.flowui");
    auto restored = Form::load("Typography.flowui", standardControls());
    check(controlFont(restored.find("Apply")->control()->properties) == chosen, "font choice changed on reload");
    UiQueue queue;
    FormTestRoot ui;
    auto view = makeFormView(restored, {}, {}, queue.dispatcher());
    auto& apply = dynamic_cast<glw::Button&>(*view->children()[0]);
    auto& other = dynamic_cast<glw::Button&>(*view->children()[1]);
    auto& footer = dynamic_cast<glw::StatusBar&>(*view->children()[2]);
    ui.root().setSize({900, 500});
    ui.mount(std::move(view));
    ui.root().layout();
    const auto footerHeight = [&] { return footer.measure({900, 500}).height; };
    const auto idleHeight = footerHeight();
    check(footer.fontOverride() == fontSpec(chosen), "Status bar font changed on reload");
    footer.showMessage(glw::LocalizedText("Working"));
    check(footerHeight() == idleHeight, "Status message lost the selected font size");
    footer.setFontOverride({});
    check(footerHeight() < idleHeight, "Status message ignored the font reset");
    footer.clearMessage();
    footer.setFontOverride(fontSpec(chosen));
    check(footerHeight() == idleHeight, "Idle text did not pick up a font change");
    const auto measure = [](glw::Button& b) { return b.measure({900, 500}).width; };
    const float initial = measure(apply);
    check(apply.fontSizeOverride() == 24 && initial > measure(other), "Button font size did not affect measurement");
    check(apply.style().text.normal == glw::Color{1, 0, 0, 1}, "Button text color lost on accent");
    check(apply.fontOverride().bold && apply.fontOverride().italic, "Designer lost font flags");
    apply.click();
    queue.applyNext();
    queue.applyNext();
    queue.applyNext();
    ui.root().styleChanged();
    ui.root().layout();
    check(!apply.fontOverride().bold && apply.fontOverride().underline, "Set Font Size must keep Set Font flags");
    check(apply.fontSizeOverride() == 36 && measure(apply) > initial, "Set Font Size failed after style change");
    check(apply.style().text.normal == glw::Color{0, 1, 0, 1}, "Set Text Color failed after style change");
    check(!other.textColorOverride() && other.fontSizeOverride() == 0, "Button typography affected siblings");
    apply.setFontOverride({});
    apply.setTextColorOverride({});
    ui.root().layout();
    check(measure(apply) == measure(other), "Reset font size did not inherit the theme");
}

void checkDynamicControls() {
    using namespace flowgui;
    auto form = Form::blank();
    FormLayout list{.kind = LayoutKind::Vertical};
    list.scroll.emplace();
    list.items.push_back({.id = "Status", .title = "Ready", .content = Control{"Label"}});
    form.root.items = {{.id = "Rows", .content = list}, {.id = "Add", .title = "Add", .content = Control{"Button"}}};
    form.root.items.front().placement.setMode(false, LayoutKind::Vertical, SlotMode::Content);
    auto& g = form.logic.addEventGraph();
    const auto add = g.addNode("event:Add.Clicked").id;
    const auto listRef = g.addNode("hostvar:Rows").id;
    const auto row = g.addNode("m:FormStackLayout.Add Horizontal Layout").id;
    const auto label = g.addNode("m:FormStackLayout.Add Label").id;
    g.nodes.back().defaults["Text"] = "File";
    const auto size = g.addNode("m:FormLabel.Set Font Size").id;
    g.nodes.back().defaults["Size"] = 24.;
    const auto meter = g.addNode("m:FormStackLayout.Add Progress Bar").id;
    const auto progress = g.addNode("m:FormProgressBar.Set Value").id;
    g.nodes.back().defaults["Value"] = 45.;
    const auto button = g.addNode("m:FormStackLayout.Add Button").id;
    g.nodes.back().defaults["Text"] = "Remove";
    g.nodes.back().defaults["Key"] = "file-7";
    const auto edit = g.addNode("m:FormStackLayout.Add Line Edit").id;
    g.nodes.back().defaults["Text"] = "Notes";
    const auto flag = g.addNode("m:FormStackLayout.Add Check Box").id;
    g.nodes.back().defaults["Text"] = "Ready";
    g.nodes.back().defaults["Checked"] = true;
    g.nodes.back().defaults["Key"] = "flag";
    const auto toggled = g.addNode("event:Rows.Toggled").id;
    const auto clicked = g.addNode("event:Rows.Button Clicked").id;
    const auto status = g.addNode("hostvar:Status").id;
    const auto report = g.addNode("m:FormLabel.Set Text").id;
    const auto toggledReport = g.addNode("m:FormLabel.Set Text").id;
    const auto clear = g.addNode("m:FormStackLayout.Clear Dynamic Children").id;
    g.connections = {
        {add, "Then", row, "In"}, {listRef, "Value", row, "Target"},
        {row, "Then", label, "In"}, {row, "Result", label, "Target"},
        {label, "Then", size, "In"}, {label, "Result", size, "Target"},
        {size, "Then", meter, "In"}, {row, "Result", meter, "Target"},
        {meter, "Then", progress, "In"}, {meter, "Result", progress, "Target"},
        {progress, "Then", button, "In"}, {row, "Result", button, "Target"},
        {button, "Then", edit, "In"}, {row, "Result", edit, "Target"},
        {edit, "Then", flag, "In"}, {row, "Result", flag, "Target"},
        {toggled, "Then", toggledReport, "In"}, {status, "Value", toggledReport, "Target"}, {toggled, "Key", toggledReport, "Text"},
        {clicked, "Then", report, "In"}, {status, "Value", report, "Target"}, {clicked, "Key", report, "Text"},
        {report, "Then", clear, "In"}, {listRef, "Value", clear, "Target"}};
    form.save("Dynamic.flowui");
    auto restored = Form::load("Dynamic.flowui", standardControls());
    UiQueue queue;
    FormTestRoot ui;
    auto view = makeFormView(restored, {}, {}, queue.dispatcher());
    auto& scroll = dynamic_cast<glw::ScrollArea&>(*view->children()[0]->children()[0]);
    auto& rows = *scroll.content();
    auto& trigger = dynamic_cast<glw::Button&>(*view->children()[1]);
    auto frame = std::make_unique<glw::WindowFrame>(std::move(view));
    auto& title = frame->titleBar();
    ui.root().setSize({1536, 768});
    ui.mount(std::move(frame));
    ui.root().layout();
    const float initial = title.size().height;
    for (int count = 0; count < 30; ++count) {
        trigger.click();
        for (int i = 0; i < 8; ++i) queue.applyNext();
        ui.root().layout();
    }
    check(initial > 0 && title.size().height == initial, "growing scroll content resized the title bar");
    check(scroll.maximumOffset().y > 0 && trigger.bounds().bottom() <= trigger.parent()->size().height + .5f,
          "growing rows must scroll inside the viewport without displacing siblings");
    ui.root().setSize({680, 400});
    ui.root().layout();
    check(title.size().height == initial && scroll.maximumOffset().y > 0, "resizing broke the title or scroll viewport");
    check(rows.children().size() == 31, "dynamic row not appended");
    const auto children = rows.children()[1]->children();
    check(children.size() == 5, "missing row controls");
    check(dynamic_cast<glw::LineEdit&>(*children[3]).text() == "Notes", "missing dynamic edit text");
    auto& checkBox = dynamic_cast<glw::CheckBox&>(*children[4]);
    check(checkBox.checked(), "missing initial check state");
    checkBox.toggle();
    queue.applyNext();
    check(dynamic_cast<glw::Label&>(*rows.children()[0]).text().source == "flag", "nested input lost its key");
    check(dynamic_cast<glw::Label&>(*children[0]).text().source == "File" &&
          children[0]->size().height > 0 && children[1]->bounds().left() >= children[0]->bounds().right(),
          "dynamic label or row layout failed");
    check(dynamic_cast<glw::ProgressBar&>(*children[1]).value() == 45, "typed progress target failed");
    dynamic_cast<glw::Button&>(*children[2]).click();
    queue.applyNext();
    queue.applyNext();
    ui.root().layout();
    check(rows.children().size() == 1 && dynamic_cast<glw::Label&>(*rows.children()[0]).text().source == "file-7",
          "clearing dynamic controls lost the static label or the button key");
    check(scroll.maximumOffset().y == 0 && title.size().height == initial, "empty list kept a stale scroll range");
}

void checkPaletteControls(const std::string& imagePlugins) {
    using namespace flowgui;
    auto form = Form::blank();
    const std::string svg = R"(<svg xmlns="http://www.w3.org/2000/svg" width="60" height="40"><circle cx="20" cy="20" r="14" fill="#EA6030"/></svg>)";
    auto picture = fg::Json::object();
    picture.set("data", fg::base64Encode(svg));
    auto image = fg::Json::object();
    image.set("image", picture);
    FormLayout row{.kind = LayoutKind::Horizontal};
    row.items = {{.id = "A", .title = "A", .content = Control{"RadioButton", fg::Json::parse(R"({"checked":true})")}},
                 {.id = "Gap", .content = Control{"Spacer"}},
                 {.id = "Divider", .content = Control{"Separator"}},
                 {.id = "B", .title = "B", .content = Control{"RadioButton", fg::Json::parse(R"({"checked":true})")}},
                 {.id = "Other", .content = Control{"RadioButton", fg::Json::parse(R"({"group":"Theme","checked":true})")}}};
    form.root.items = {
        {.id = "Meter", .content = Control{"ProgressBar"}},
        {.id = "Input", .content = Control{"Slider", fg::Json::parse(R"({"step":5,"value":25})")}},
        {.id = "Photo", .content = Control{"Image", image}},
        {.id = "Options", .content = std::move(row)},
        {.id = "Third", .content = Control{"RadioButton", fg::Json::parse(R"({"group":"Theme"})")}}
    };
    form.normalizeRadioGroups("B");
    auto& graph = form.logic.addEventGraph();
    const auto moved = graph.addNode("event:Input.Value Changed").id;
    const auto bar = graph.addNode("hostvar:Meter").id;
    const auto update = graph.addNode("m:FormProgressBar.Set Value").id;
    const auto selected = graph.addNode("event:A.Selected").id;
    const auto photo = graph.addNode("hostvar:Photo").id;
    const auto source = graph.addNode("fn:Probe.Test Image").id;
    auto& swap = graph.addNode("m:FormImage.Set Image");
    graph.connections = {{moved, "Then", update, "In"}, {moved, "Value", update, "Value"}, {bar, "Value", update, "Target"},
                         {source, "Image", swap.id, "Image"}, {selected, "Then", source, "In"}, {source, "Then", swap.id, "In"}, {photo, "Value", swap.id, "Target"}};
    form.save("Palette-roundtrip.flowui");
    const auto restored = Form::load("Palette-roundtrip.flowui", standardControls());
    UiQueue queue;
    FormTestRoot ui;
    std::weak_ptr<fg::AsyncExecutor> worker;
    auto view = makeFormView(restored, {}, imagePlugins, queue.dispatcher(), &worker);
    auto& meter = dynamic_cast<glw::ProgressBar&>(*view->children()[0]);
    auto& slider = dynamic_cast<glw::Slider&>(*view->children()[1]);
    auto& pictureView = dynamic_cast<glw::ImageView&>(*view->children()[2]);
    const auto& options = view->children()[3]->children();
    auto& a = dynamic_cast<glw::RadioButton&>(*options[0]);
    auto& b = dynamic_cast<glw::RadioButton&>(*options[3]);
    auto& other = dynamic_cast<glw::RadioButton&>(*options[4]);
    auto& third = dynamic_cast<glw::RadioButton&>(*view->children()[4]);
    ui.root().setSize({800, 480});
    ui.mount(std::move(view));
    glw::paint::DrawList list;
    ui.root().paint(list);
    check(pictureView.imageSize().width == 60, "embedded image must work without its source file");
    ui.root().setSize({480, 240});
    ui.root().layout();
    check(pictureView.size().height < 240 && pictureView.size().height > 0 &&
          third.bounds().bottom() <= 240, "image must fit the available space alongside the other controls");
    check(slider.value() == 25 && slider.step() == 5 && meter.value() == 0, "range control settings");
    check(!a.checked() && b.checked() && other.checked(), "radio groups must keep the designer's initial selection");
    check(options[1]->size().width > 200 && options[2]->size().width == 8, "horizontal spacer and automatic separator");
    slider.focus();
    ui.root().dispatch(glw::platform::KeyChanged{1, glw::platform::Key::Right, {}, true, false});
    queue.applyNext();
    check(slider.value() == 30 && meter.value() == 30, "slider must update the progress bar through Logic");
    slider.setValue(55);
    a.toggle();
    queue.applyNext();
    check(a.checked() && !b.checked() && other.checked() && pictureView.imageSize().width == 80,
          "a plugin without Graphics must be able to display its decoded image");
    third.setChecked(true);
    check(third.checked() && !other.checked() && a.checked() && worker.lock()->waitIdle(2000) && queue.empty(),
          "named groups must work across layout boundaries without emitting programmatic events");
}

void checkInputAndDataControls() {
    using namespace flowgui;
    auto form = Form::blank();
    check(form.add({.id = "Tabs", .content = FormLayout{.kind = LayoutKind::Tabs}}, {}), "add a tab view to the form");
    check(form.add({.id = "Filters", .title = "Filters", .content = FormLayout{.kind = LayoutKind::Vertical}}, {.container = "Tabs"}),
          "add the first tab page");
    check(form.add({.id = "Results", .title = "Results", .content = FormLayout{.kind = LayoutKind::Vertical}},
                   {.container = "Tabs", .index = 1}), "add the second tab page");
    form.layout("Tabs")->initialTab = "Results";
    check(!form.add({.id = "Invalid", .content = Control{"Label"}}, {.container = "Tabs"}),
          "a control must belong to a page layout");
    const auto add = [&](const char* id, const char* type, const char* properties, const char* page) {
        const auto position = form.layout(page)->items.size();
        check(form.add({.id = id, .content = Control{type, fg::Json::parse(properties)}},
                       {.container = page, .index = position}), "add a supported control to a tab");
    };
    add("Choices", "ComboBox", R"({"items":[{"id":"recent","label":"Recent"},{"id":"all","label":"All"}],"selected":"all"})", "Filters");
    add("Limit", "SpinBox", R"({"minimum":1,"maximum":10,"value":3,"decimals":1})", "Filters");
    add("List", "ListView", R"({"items":[{"id":"old","label":"Earlier"}]})", "Filters");
    add("Table", "TableView", R"({"columns":[{"id":"name","label":"Name"},{"id":"total","label":"Total"}],"editable":true})", "Results");
    add("Log", "TextEdit", R"({"text":"Ready\nStarted","readOnly":true})", "Results");
    add("Tree", "TreeView", R"({"nodes":[{"id":"base","label":"Base"},{"id":"leaf","label":"Leaf","parent":"base"}],"expandAll":true})", "Results");
    add("Output", "Label", "{}", "Results");
    check(!form.canMove("Tabs", {.container = "Filters"}) && !form.canMove("Choices", {.container = "Tabs"}),
          "a tab view cannot move into itself, and controls remain inside pages");

    auto& graph = form.logic.addEventGraph();
    auto previous = graph.addNode("event:Form.Opened").id;
    const auto command = [&](const char* definition, const char* target, std::map<std::string, fg::Value> defaults = {}) {
        auto& op = graph.addNode(definition);
        for (auto& [key, value] : defaults) op.defaults.emplace(key, std::move(value));
        const auto id = op.id;
        const auto reference = graph.addNode(std::string("hostvar:") + target).id;
        graph.connections.insert(graph.connections.end(), {{previous, "Then", id, "In"}, {reference, "Value", id, "Target"}});
        previous = id;
        return id;
    };
    command("m:FormComboBox.Set Selected Key", "Choices", {{"Key", "recent"}});
    command("m:FormSpinBox.Set Value", "Limit", {{"Value", 20.0}});
    command("m:FormListView.Add Item", "List", {{"Key", "new"}, {"Text", "Latest"}});
    command("m:FormTreeView.Add Node", "Tree", {{"Key", "new"}, {"Text", "New child"}, {"Parent", "base"}});
    command("m:FormTextEdit.Append Line", "Log", {{"Text", "Finished"}});
    const auto addRow = command("m:FormTableView.Add Row", "Table");
    auto& array = graph.addNode("array.make");
    array.props["count"] = "1";
    array.defaults["[0]"] = "January";
    graph.connections.push_back({array.id, "Array", addRow, "Values"});
    command("m:FormTableView.Set Cell", "Table", {{"Row", 0}, {"Column", "total"}, {"Text", "42"}});
    const auto readCell = command("m:FormTableView.Get Cell", "Table", {{"Row", 0}, {"Column", "total"}});
    const auto write = command("m:FormLabel.Set Text", "Output");
    graph.connections.push_back({readCell, "Result", write, "Text"});
    command("m:FormTabView.Set Active Tab", "Tabs", {{"Key", "Filters"}});

    auto& select = form.logic.addEventGraph("Page changes");
    const auto tabEvent = select.addNode("event:Tabs.Active Tab Changed").id;
    const auto output = select.addNode("hostvar:Output").id;
    const auto caption = select.addNode("m:FormLabel.Set Text").id;
    select.connections = {{tabEvent, "Then", caption, "In"}, {tabEvent, "Key", caption, "Text"}, {output, "Value", caption, "Target"}};

    form.save("InputControls-roundtrip.flowui");
    const auto restored = Form::load("InputControls-roundtrip.flowui", standardControls());
    UiQueue queue;
    std::weak_ptr<fg::AsyncExecutor> worker;
    auto view = makeFormView(restored, {}, {}, queue.dispatcher(), &worker);
    auto& tabs = dynamic_cast<FormTabView&>(*view->children()[0]);
    check(tabs.count() == 2 && tabs.activeKey() == "Results", "the initial tab and nested layouts must survive loading");
    const auto& controls = tabs.content(0)->children();
    const auto& results = tabs.content(1)->children();
    const auto& combo = dynamic_cast<const glw::ComboBox&>(*controls[0]);
    const auto& spin = dynamic_cast<const glw::SpinBox&>(*controls[1]);
    check(combo.current() == 1 && combo.items()[1].source == "All" && spin.value() == 3,
          "initial keyed selection and numeric value must be restored");
    worker.lock()->postEvent("Form.Opened");
    for (int i = 0; i < 10; ++i) queue.applyNext();
    const auto& list = dynamic_cast<const glw::ListView&>(*controls[2]);
    const auto& table = dynamic_cast<const glw::TableView&>(*results[0]);
    const auto& text = dynamic_cast<const glw::TextEdit&>(*results[1]);
    const auto& tree = dynamic_cast<const glw::TreeView&>(*results[2]);
    const auto& label = dynamic_cast<const glw::Label&>(*results[3]);
    check(combo.current() == 0 && spin.value() == 10 && list.model()->count() == 2, "Logic must update the input controls and list");
    check(table.model()->rowCount() == 1 && table.model()->header(1).source == "Total" && label.text().source == "42",
          "Logic must append a row and read its updated cell by column key");
    check(text.readOnly() && text.text() == "Ready\nStarted\nFinished", "Logic must append text to a read-only view");
    check(tree.model()->childCount(tree.model()->child({}, 0)) == 2, "Logic must append to the requested tree parent");
    check(tabs.activeKey() == "Filters", "Logic must select a tab by its stable key");
    tabs.setCurrent(1);
    queue.applyNext();
    check(label.text().source == "Results", "a user tab change must emit the page key");
}
}

int main(int argc, char** argv) {
    using namespace flowgui;
    try {
        check(argc == 9, "expected the plugin directory and the form examples");
        std::cerr << "Testing layout\n";
        checkTrackSizing();
        checkSlotSizing();
        checkSlotDrag();
        checkControlDashboard(argv[4]);
        std::cerr << "Testing window lifetime\n";
        checkExitClosesTheFormSession("std.exit");
        checkExitClosesTheFormSession("form.exit");
        checkChildExitScope(false);
        checkChildExitScope(true);
        std::cerr << "Testing chart compatibility\n";
        checkSetSlice();
        checkTreeMap();
        checkLegacyChartPoints();
        checkSharedChartItems();
        std::cerr << "Testing dialogs and controls\n";
        checkDialogs();
        checkPanelAndTheme();
        checkBasicControls();
        checkTextPlacement();
        checkTextOverflow();
        checkLineSpacing();
        checkTextSelection();
        checkInitialText();
        checkTextBlocks();
        checkTextRangeStyle();
        checkControlLifetime();
        checkControlTypography();
        checkPortableFonts(std::filesystem::path(argv[3]).parent_path());
        checkDynamicControls();
        checkMenusAndDocks();
        checkDockableToolbar();
        std::cerr << "Testing control references\n";
        checkReusableTargets();
        checkDeletedTarget();
        std::cerr << "Testing chart editing\n";
        checkAppendSinglePoint();
        checkChartDecorationAndColors(true);
        checkChartDecorationAndColors(false);
        checkChartGetters();
        std::cerr << "Testing timers and live charts\n";
        checkFormTimers();
        checkZeroIntervalChart();
        checkLiveCharts(argv[6]);
        checkEventsHistory(argv[7]);
        std::cerr << "Testing palette and desktop controls\n";
        checkPaletteControls((std::filesystem::path(argv[1]).parent_path() / "imageplugins").string());
        checkDesktopControls();
        checkProjectActions();
        checkLegacyProjectActions();
        checkDashboardControls();
        std::cerr << "Testing image updates\n";
        checkImageUpdates(argv[1]);
        std::cerr << "Testing canvas drawing\n";
        checkCanvasDrawing(argv[1]);
        std::cerr << "Testing list row controls\n";
        checkItemForms(std::filesystem::path(argv[3]).parent_path(), argv[1]);
        std::cerr << "Testing application logic\n";
        checkApplicationLogic();
        std::cerr << "Testing disk analyser\n";
        checkDiskAnalyser(std::filesystem::path(argv[3]).parent_path(), argv[1]);
        std::cerr << "Testing text file compare\n";
        checkTextFileCompare(std::filesystem::path(argv[3]).parent_path(), argv[1]);
        std::cerr << "Testing embedded forms\n";
        checkEmbeddedEvents(std::filesystem::path(argv[3]).parent_path());
        checkFormComposition(argv[1]);
        checkWindowTargets();
        std::cerr << "Testing plugin package\n";
        checkPluginPackage(argv[8]);
        std::cerr << "Testing input and data controls\n";
        checkInputAndDataControls();
        std::cerr << "Testing project round trip\n";
        auto form = Form::load(argv[5], standardControls());
        check(form.timers.empty(), "forms without timers must have no scheduled events");
        form.find("PriceChart")->title = "Renamed";
        form.find("PriceChart")->control()->properties.set("legend", false);
        form.root.columns = 3;
        form.root.rowWeights = {0, 3};
        form.root.columnWeights = {automaticWeight, 2};
        check(form.move("PriceChart", {.cell = {0, 0}}), "chart did not move to the first cell");
        const auto* swapped = form.root.itemAt({1, 0});
        check(swapped && swapped->id == "RefreshButton", "occupied drop did not swap the cells");
        check(!form.move("PriceChart", {.cell = {0, 0}}), "drop onto itself should preserve the grid");
        form.save("Dashboard.flowui");
        const auto& catalog = standardControls();
        auto loaded = Form::load("Dashboard.flowui", catalog);
        auto* chart = loaded.find("PriceChart");
        check(loaded.root.rows == 2 && loaded.root.columns == 3 && chart && chart->cell == Cell{0, 0}, "layout lost on save");
        check(loaded.root.rowWeights == form.root.rowWeights && loaded.root.columnWeights == form.root.columnWeights,
              "grid weights lost on save");
        check(chart->title == "Renamed" && !chart->control()->properties["legend"].asBool(true),
              "control properties lost on save");
        UiQueue queue;
        for (const std::string type : {"LineChart", "PieChart"}) {
            chart->control()->type = type;
            auto preview = makeFormView(loaded, {}, {}, queue.dispatcher());
            auto independent = makeFormView(loaded, {}, {}, queue.dispatcher());
            const auto view = preview->children()[0]->children().front().get();
            auto& refresh = dynamic_cast<glw::Button&>(*preview->children()[3]->children().front());
            for (int click = 0; click < 2; ++click) {
                refresh.click();
                queue.applyNext();
                if (auto* line = dynamic_cast<glw::LineChart*>(view)) {
                    check(line->series().size() == 1 && line->series()[0]->data().size() == 5, "line series was not replaced");
                    check(line->series()[0]->data().y(0) == (click == 0 ? 10 : 15), "wrong line data after click");
                } else {
                    auto& pie = dynamic_cast<glw::PieChart&>(*view);
                    check(pie.sliceCount() == 5 && pie.slice(0).value == (click == 0 ? 10 : 15), "wrong data after click");
                }
            }
            auto& otherButton = dynamic_cast<glw::Button&>(*independent->children()[3]->children().front());
            otherButton.click();
            queue.applyNext();
            const auto otherView = independent->children()[0]->children().front().get();
            if (auto* line = dynamic_cast<glw::LineChart*>(otherView))
                check(line->series()[0]->data().y(0) == 10, "line preview shares script state");
            else
                check(dynamic_cast<glw::PieChart&>(*otherView).slice(0).value == 10, "pie preview shares script state");
        }
        auto fileDashboard = Form::load(argv[2], catalog);
        check(fileDashboard.requiredPlugins == std::vector<std::string>{"FileSystem"}, "missing FileSystem dependency");
        auto view = makeFormView(fileDashboard, argv[2], argv[1], queue.dispatcher());
        auto& load = dynamic_cast<glw::Button&>(*view->children()[0]->children().front());
        auto& line = dynamic_cast<glw::LineChart&>(*view->children()[1]->children().front());
        for (int click = 0; click < 2; ++click) {
            load.click();
            queue.applyNext();
            check(line.series().size() == 1 && line.series()[0]->data().size() == 6, "wrong number of prices from the file");
            check(line.series()[0]->data().y(0) == 10.5 && line.series()[0]->data().y(5) == 19.25, "wrong prices from the file");
        }

        auto nested = Form::load(argv[3], catalog);
        check(nested.find("LoadButton")->placement.width == glw::SizePolicy::Fixed, "nested placement did not load");
        check(!nested.move("Dashboard", {.container = "Charts"}), "moving a layout into its descendant must be rejected");
        check(!nested.move("LoadButton", {.container = "Charts"}), "moving into an occupied cell in another grid must be rejected");
        const DropLocation beforeActions{.container = "Dashboard"};
        check(nested.move("Charts", beforeActions), "could not reorder stack items");
        check(nested.layout("Dashboard")->items.front().id == "Charts", "stack order did not change");
        check(nested.move("Charts", {.container = "Dashboard", .index = 2}), "could not move stack item to the end");
        check(nested.move("LoadButton", beforeActions), "could not move between containers");
        check(nested.layout("Actions")->items.empty(), "source container still holds moved widget");
        check(nested.move("LoadButton", {.container = "Actions"}), "could not move into an earlier sibling");
        auto* actions = nested.layout("Actions");
        actions->setKind(LayoutKind::Grid);
        check(actions->itemAt({0, 0})->id == "LoadButton", "grid conversion did not place the first child");
        actions->setKind(LayoutKind::Vertical);
        actions->margins = {12, 23, 34, 45};
        nested.root.margins = {0, 12, 0, 8};
        nested.find("Actions")->title = " ";
        nested.save("NestedDashboard-roundtrip.flowui");
        const auto restored = Form::load("NestedDashboard-roundtrip.flowui", catalog);
        auto secondView = makeFormView(restored, argv[3], argv[1], queue.dispatcher());
        auto& dashboard = *secondView->children()[0]->children()[0];
        auto& actionContents = *dashboard.children()[0];
        auto& chartContents = *dashboard.children()[1];
        auto& nestedButton = dynamic_cast<glw::Button&>(*actionContents.children()[0]);
        auto& nestedChart = dynamic_cast<glw::LineChart&>(*chartContents.children()[0]->children()[0]);
        secondView->measure({1000, 720});
        secondView->arrange({0, 0, 1000, 720});
        check(secondView->padding() == glw::Insets{0, 12, 0, 8} && actionContents.padding() == glw::Insets{12, 23, 34, 45},
              "layout margins did not round-trip to the root and nested layout");
        check(restored.find("Actions")->title == "Actions" && dashboard.children().size() == 2 &&
              actionContents.children().size() == 1, "layout names must stay in the model without adding displayed controls");
        check(nestedButton.bounds().top() >= 23 && nestedButton.bounds().left() >= 12,
              "nested control did not respect the layout margins");
        check(nestedButton.horizontalSizePolicy() == glw::SizePolicy::Fixed &&
              nestedButton.verticalAlignment() == glw::Alignment::Start &&
              nestedChart.horizontalSizePolicy() == glw::SizePolicy::Expanding, "placement lost on save or render");
        check(nestedChart.size().width > nestedButton.size().width, "expanding chart did not get the space in the stack");
        nestedButton.click();
        queue.applyNext();
        check(nestedChart.series()[0]->data().y(5) == 19.25, "nested controls did not keep their script bindings");

        auto removing = restored;
        check(!removing.remove(""), "root layout must remain in the form");
        const auto removed = removing.remove("Actions");
        check(removed && removed->parent == "Dashboard" && removed->controls == std::vector<std::string>{"LoadButton"} &&
              !removing.find("LoadButton") && removing.find("PriceChart"), "removing a layout must remove only its own subtree");

        fg::Runtime authoring;
        auto& registry = authoring.registry();
        registerFormNodes(registry);
        restored.forEachControl([&](const FormItem& item) { findControl(catalog, item.control()->type).bind(registry, item); });
        const auto* eventDef = registry.findNode("event:LoadButton.Clicked");
        const auto* functionDef = registry.findNode("fn:PriceChart.SetSeries");
        registry.beginSource(controlBindingSource);
        registry.addEvent("Main");
        fg::NodeDef nativeEvent;
        nativeEvent.id = "event:Native";
        nativeEvent.op = fg::NodeOp::Event;
        registry.addNode(std::move(nativeEvent));
        registry.endSource();
        bool refusedPermanent = false;
        try { registry.addTransientEvent("Main"); } catch (const std::logic_error&) { refusedPermanent = true; }
        check(refusedPermanent && !registry.takeTransientEvent("Main") && !registry.takeTransientEvent("Native") &&
              registry.findNode("event:Main") && registry.findNode("event:Native"),
              "permanent events must remain protected even when tagged as form controls");
        registry.beginPluginSource("test-plugin");
        bool refusedPlugin = false;
        try { registry.addTransientEvent("Plugin"); } catch (const std::logic_error&) { refusedPlugin = true; }
        check(refusedPlugin && !registry.takeTransientEvent("LoadButton.Clicked") && registry.findEvent("LoadButton.Clicked"),
              "plugins must not be able to register or withdraw host events");
        registry.endSource();
        const auto retiredEvent = registry.takeTransientEvent("LoadButton.Clicked");
        const auto retiredFunction = registry.takeFunction("PriceChart.SetSeries");
        check(eventDef && eventDef == retiredEvent.get() && functionDef && functionDef == retiredFunction.get(),
              "existing programs need their original control definitions");
        check(!registry.findNode("event:LoadButton.Clicked") && !registry.findNode("fn:PriceChart.SetSeries"),
              "deleted control bindings still appear in the registry");
        auto replacement = *restored.find("PriceChart");
        std::vector<std::unique_ptr<fg::NodeDef>> remainingBindings;
        for (const auto* event : registry.events())
            if (event->name.starts_with("PriceChart.")) remainingBindings.push_back(registry.takeTransientEvent(event->name));
        for (const auto* function : registry.functions())
            if (function->name.starts_with("PriceChart.")) remainingBindings.push_back(registry.takeFunction(function->name));
        findControl(catalog, replacement.control()->type).bind(registry, replacement);
        check(registry.findNode("fn:PriceChart.SetSeries") != functionDef, "replacement must get a new definition");
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
    return 0;
}
