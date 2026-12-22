// SPDX-License-Identifier: GPL-3.0-only
#include "TutorialSamples.hpp"

#include <FlowGraph/Compiler.hpp>
#include <GLWidgets/Widgets/Application.hpp>
#include <FlowGraph/Json.hpp>
#include <FlowGraphEditorCore/RunSession.hpp>
#include <FlowGraphGLEditor/Studio.hpp>
#ifdef FG_STUDIO_FLOWGUI
#include "Form.hpp"
#endif

#include <algorithm>
#include <map>
#include <set>
#include <utility>
#include <tuple>

namespace flowstudio {
namespace {
using glw::tr;
using Page = Tutorials::Page;
using Demo = Tutorials::Demo;
using PracticeStep = Tutorials::PracticeStep;
using RunState = fged::core::RunState;

bool sameValue(const fg::Value& actual, const fg::Value& expected) {
    if (actual.isNull() && expected.isNumber()) return expected.toFloat() == 0;
    if (actual.isNumber() && expected.isNumber()) return actual.toFloat() == expected.toFloat();
    return actual == expected;
}

class Practice : public std::enable_shared_from_this<Practice> {
public:
    Practice(const TutorialSample& sample, fged::gl::Studio& editor, const flowgui::Form* form)
        : sample_(sample), editor_(editor), document_(editor.document()), run_(editor.runSession()),
#ifdef FG_STUDIO_FLOWGUI
          form_(form),
#endif
          formProject_(sample.type == ProjectType::Form),
          solution_(fg::Json::parse(std::string(sample.document))),
          script_(fg::Script::fromJson(formProject_ ? solution_["logic"] : solution_)),
          handler_(script_.graphs.at(0)), function_(script_.graphs.at(1)), variable_(script_.variables.at(0)),
          page_(formProject_ ? Page::FormLogic : Page::Script) {
#ifdef FG_STUDIO_FLOWGUI
        if (form_) form_->forEachControl([this](const auto& item) { originalControls_.insert(item.id); });
#else
        (void)form;
#endif
    }

    ~Practice() {
        if (finished_) run_.finished.disconnect(finished_);
        if (paused_) run_.paused.disconnect(paused_);
        if (fired_) run_.linkFired.disconnect(fired_);
    }

    std::vector<PracticeStep> steps();

private:
    using StepList = std::vector<PracticeStep>;
    struct GraphNodes {
        const fg::Graph* graph = nullptr;
        std::map<fg::NodeId, const fg::Node*> nodes;
        const fg::Node* find(fg::NodeId id) const {
            const auto it = nodes.find(id);
            return it == nodes.end() ? nullptr : it->second;
        }
    };

    void addFormSteps(StepList& steps);
    void addGraphSteps(StepList& steps, const fg::Graph& expected);
    void addRunSteps(StepList& steps);
    void observeRun();
    void watchSink();
    void focus(const fg::Graph& expected);
    const fg::Graph* findGraph(const fg::Graph& expected) const;
    GraphNodes matchNodes(const fg::Graph& expected) const;
    std::string title(const fg::Node& node) const;
    Demo previewDemo() const;
    std::string controlId(std::string_view expected) const;
    std::string definition(const fg::Node& node) const;
    bool reachedCall() const;
    const fg::Node* call(const GraphNodes& matched) const;

    const TutorialSample& sample_;
    fged::gl::Studio& editor_;
    fged::core::Document& document_;
    fged::core::RunSession& run_;
#ifdef FG_STUDIO_FLOWGUI
    std::string actionId(std::string_view caption = {}) const;
    const flowgui::Form* form_;
#endif
    bool formProject_;
    const fg::Json solution_;
    const fg::Script script_;
    const fg::Graph& handler_;
    const fg::Graph& function_;
    const fg::VariableDecl& variable_;
    Page page_;
#ifdef FG_STUDIO_FLOWGUI
    std::set<std::string, std::less<>> originalControls_;
#endif

    int finished_ = 0, paused_ = 0, fired_ = 0;
    bool ran_ = false, hitSink_ = false;
    std::string pausedGraph_, watchedGraph_;
    fg::NodeId pausedNode_ = 0, watchedNode_ = 0;
};

std::vector<PracticeStep> Practice::steps() {
    auto self = shared_from_this();
    StepList steps;
    if (formProject_) addFormSteps(steps);
    steps.push_back({{page_, "myScript", tr("Create a variable"),
        tr("Click + on Variables in My Script and name the new variable {name}.").arg("name", variable_.name),
        {Demo::Add, tr("Variables"), variable_.name}},
        [self] { return self->document_.script().findVariable(self->variable_.name) != nullptr; }});
    if (variable_.type == "map<string,int>") {
        steps.push_back({{page_, "details", tr("Create a map"),
            tr("Select {name} in My Script. In Details set Container to Map. Each key will hold a gem count.")
                .arg("name", variable_.name),
            {Demo::Click, tr("Container"), tr("Map")}},
            [self] {
                const auto* actual = self->document_.script().findVariable(self->variable_.name);
                return actual && actual->type.starts_with("map<");
            }});
        steps.push_back({{page_, "details", tr("Set the key and value types"),
            tr("Set Key type to string for gem names and Type to int for counts."),
            {Demo::Edit, tr("Key type"), "string", tr("Type"), "int"}},
            [self] {
                const auto* actual = self->document_.script().findVariable(self->variable_.name);
                return actual && actual->type == self->variable_.type;
            }});
    } else {
        const auto value = variable_.def.toString();
        steps.push_back({{page_, "details", tr("Set the variable type and default"),
            (variable_.type == "int"
                ? tr("Select {name} in My Script. In Details set Type to int and Default to {value}.")
                : tr("Select {name} in My Script. In Details set Type to float and Default to {value}."))
                .arg("name", variable_.name).arg("value", value),
            {Demo::Edit, tr("Type"), variable_.type, tr("Default"), value}},
            [self] {
                const auto* actual = self->document_.script().findVariable(self->variable_.name);
                return actual && actual->type == self->variable_.type && sameValue(actual->def, self->variable_.def);
            }});
    }
    steps.push_back({{page_, "myScript", tr("Create a function"),
        tr("Click + on Functions in My Script and name the new function {name}.").arg("name", function_.name),
        {Demo::Add, tr("Functions"), function_.name}},
        [self] { return self->findGraph(self->function_) != nullptr; }});

    for (const bool input : {true, false}) {
        const auto& params = input ? function_.inputs : function_.outputs;
        for (const auto& param : params) {
            steps.push_back({{page_, "details", input ? tr("Add a function input") : tr("Add a function output"),
                (input ? tr("Select {function} in My Script. In Details click + on Inputs and set Name to {pin} and Type to {type}.")
                       : tr("Select {function} in My Script. In Details click + on Outputs and set Name to {pin} and Type to {type}."))
                    .arg("function", function_.name).arg("pin", param.name).arg("type", param.type),
                {Demo::Add, input ? tr("Inputs") : tr("Outputs"), param.name, tr("Type"), param.type}},
                [self, input, &param] {
                    const auto* graph = self->findGraph(self->function_);
                    if (!graph) return false;
                    const auto& pins = input ? graph->inputs : graph->outputs;
                    return std::ranges::any_of(pins, [&](const fg::ParamDecl& pin) {
                        return pin.name == param.name && pin.type == param.type && !pin.byRef;
                    });
                }});
        }
    }
    addGraphSteps(steps, function_);
    addGraphSteps(steps, handler_);
    addRunSteps(steps);
    steps.push_back({{page_, "graph", tr("Practice complete"),
        tr("You built and connected a graph, ran it, and stepped through a function in the debugger. You can keep editing this project.")}});
    return steps;
}

#ifdef FG_STUDIO_FLOWGUI
// Project actions are shared across forms. Match the learner's generated key
// by its display text, including after removing and recreating an action.
std::string Practice::actionId(std::string_view caption) const {
    constexpr std::string_view prefix = "hostvar:Action.";
    for (const auto* node : document_.registry().hostVariables())
        if (node->id.starts_with(prefix) && (caption.empty() || node->title == caption))
            return node->id.substr(prefix.size());
    return {};
}
#endif

void Practice::addFormSteps(StepList& steps) {
#ifdef FG_STUDIO_FLOWGUI
    auto self = shared_from_this();
    for (const auto expectedId : sample_.buildControls) {
        const auto& controls = solution_["layout"]["items"].items();
        const auto control = std::ranges::find_if(controls, [&](const fg::Json& item) { return item["id"].asString() == expectedId; });
        if (control == controls.end()) continue;
        const auto type = (*control)["type"].asString();
        const auto caption = (*control)["title"].asString();
        const auto name = std::string(expectedId);
        const bool chart = type == "LineChart";
        steps.push_back({{Page::Designer, "form-palette", tr("Add a control to the form"),
            chart ? tr("Drag a Line Chart from Palette onto the form.")
                : type == "Button" ? tr("Drag a Button from Palette onto the form.")
                                   : tr("Drag a Label from Palette onto the form."),
            {Demo::Drag, chart ? tr("Line Chart") : tr(type), tr("Form"), chart ? tr("Charts") : tr("Controls")}},
            [self, type] {
                bool exists = false;
                self->form_->forEachControl([&](const auto& item) {
                    exists |= !self->originalControls_.contains(item.id) && item.control()->type == type;
                });
                return exists;
            }});
        steps.push_back({{Page::Designer, "form-details", tr("Name the control"),
            tr("Select the control you just added. In Details under Identity, set Name to {name}.").arg("name", name),
            {Demo::Edit, tr("Name"), name}},
            [self, name] { return !self->controlId(name).empty(); }});
        steps.push_back({{Page::Designer, "form-details", tr("Set the display text"),
            (chart ? tr("Set Title to '{text}' in Details.") : tr("Set Text to '{text}' in Details.")).arg("text", caption),
            {Demo::Edit, chart ? tr("Title") : tr("Text"), caption}},
            [self, name, caption] {
                const auto* item = self->form_->find(self->controlId(name));
                return item && item->title == caption;
            }});
    }
    if (sample_.compareLayouts) {
        steps.push_back({{Page::Designer, "form-details", tr("Arrange a row"),
            tr("Select Root Layout in Inspector. In Details change Layout type to Horizontal to put the controls side by side."),
            {Demo::Click, tr("Layout type"), tr("Horizontal")}},
            [self] { return self->form_->root.kind == flowgui::LayoutKind::Horizontal; }, {}, false});
        steps.push_back({{Page::Designer, "form-details", tr("Arrange a column"),
            tr("Change Layout type back to Vertical. The same controls now stack from top to bottom."),
            {Demo::Click, tr("Layout type"), tr("Vertical")}},
            [self] { return self->form_->root.kind == flowgui::LayoutKind::Vertical; }});
    }
    if (!solution_["actions"].items().empty()) {
        const auto caption = solution_["actions"].items().front()["settings"]["text"].asString();
        steps.push_back({{Page::Designer, "form-project", tr("Add action"),
            tr("In Project, click + next to Actions."), {Demo::Add, tr("Actions"), tr("Action")}},
            [self] { return !self->actionId().empty(); }});
        steps.push_back({{Page::Designer, "form-details", tr("Set the display text"),
            tr("Set Text to '{text}' in Details.").arg("text", caption), {Demo::Edit, tr("Text"), caption}},
            [self, caption] { return !self->actionId(caption).empty(); }});
        steps.push_back({{Page::Designer, "form-details", tr("Toolbar"),
            tr("Select Tools in Inspector. In Details, click + next to Actions and choose Calculate."), {Demo::Add, tr("Actions"), caption}},
            [self, caption] {
                const auto* tools = self->form_->find("Tools");
                const auto id = self->actionId(caption);
                return tools && tools->control() && !id.empty() &&
                    std::ranges::any_of(tools->control()->properties["menus"].items(),
                        [&](const auto& row) { return row["action"].asString() == id; });
            }});
        steps.push_back({{Page::Designer, "form-details", tr("Context Menu"),
            tr("Select TotalLabel in Inspector. In Details, expand Context Menu and check Calculate."), {Demo::Click, tr("Context Menu"), caption}},
            [self, caption] {
                const auto* label = self->form_->find(self->controlId("TotalLabel"));
                const auto id = self->actionId(caption);
                return label && label->control() && !id.empty() &&
                    std::ranges::any_of(label->control()->properties["contextActions"].items(),
                        [&](const auto& entry) { return entry.asString() == id; });
            }});
    }
    steps.push_back({{Page::Designer, "form-details", tr("Create an event handler"), tr(sample_.openEvent),
        {Demo::Click, tr(title(handler_.nodes.front())), tr("Edit Logic")}},
        [self] { return self->findGraph(self->handler_) != nullptr; }});
#else
    (void)steps;
#endif
}

Demo Practice::previewDemo() const {
    if (!sample_.previewControl) return {Demo::Watch, tr("Timer"), tr("Timeout")};
    return {Demo::Click, tr("Preview"), sample_.previewControl};
}

std::string Practice::title(const fg::Node& node) const {
    if (node.def == "func.entry") return function_.name;
    if (node.def.starts_with("hostvar:")) return node.def.substr(8);
    if (node.def.starts_with("event:") || node.def.starts_with("m:"))
        return node.def.substr(node.def.find_last_of(".:") + 1);
    return fg::nodeTitle(node, document_.registry().findNode(node.def));
}

void Practice::addGraphSteps(StepList& steps, const fg::Graph& expected) {
    auto self = shared_from_this();
    const auto open = [self, &expected] { self->focus(expected); };
    // The same solution drives both the illustration and the completion check. Place a
    // control getter before its method so the learner can drag from its Value pin.
    const auto place = [&](const fg::Node& node, glw::LocalizedText hint, Demo demo) {
        const bool member = demo.kind == Demo::Drag && !node.def.starts_with("m:");
        steps.push_back({{page_, member ? "myScript" : "graph", tr("Place a node"), std::move(hint), std::move(demo)},
            [self, &expected, &node] { return self->matchNodes(expected).find(node.id) != nullptr; }, open});
    };
    for (const auto& node : expected.nodes) {
        if (node.def == "func.entry" || node.def.starts_with("event:") || node.def.starts_with("m:")) continue;
        const auto name = title(node);
        if (node.def == "var.get" || node.def == "var.set") {
            const auto variable = node.prop("name");
            place(node, tr("Drag {variable} from Variables into empty graph space. Choose {action}.")
                .arg("variable", variable).arg("action", name),
                {Demo::Drag, variable, tr("Graph"), tr("Variables"), name});
        } else if (node.def == "func.call") {
            place(node, tr("Drag {name} from Functions in My Script onto the event graph.").arg("name", name),
                {Demo::Drag, name, tr("Graph"), tr("Functions")});
        } else if (node.def.starts_with("hostvar:")) {
            place(node, tr("In My Script, drag {name} from Form Controls onto the graph.").arg("name", name),
                {Demo::Drag, name, tr("Graph"), tr("Form Controls")});
        } else {
            const auto category = editor_.nodeCategory(node.def);
            place(node, tr("Right-click empty graph space. Search for {name} and select it under {category}.")
                .arg("name", name).arg("category", category),
                {Demo::Search, tr("Right-click"), name, tr("Category"), category});
        }
    }
    for (const auto& edge : expected.connections) {
        const auto& method = *expected.findNode(edge.toNode);
        if (edge.toPin != "Target" || !method.def.starts_with("m:")) continue;
        const auto control = title(*expected.findNode(edge.fromNode));
        const auto name = title(method);
        place(method, tr("Drag the Value pin of {control} to empty space. Choose {method} under {category}.")
            .arg("control", control).arg("method", name).arg("category", editor_.nodeCategory(method.def)),
            {Demo::Drag, "Value", tr("Graph"), control, name});
    }

    for (const auto& edge : expected.connections) {
        const auto from = title(*expected.findNode(edge.fromNode));
        const auto to = title(*expected.findNode(edge.toNode));
        const bool exec = edge.fromPin == "Then";
        auto hint = exec ? tr("Drag the triangle on the right of {from} to the triangle on the left of {to}.")
                         : tr("Drag {output} on {from} to {input} on {to}.")
                               .arg("output", edge.fromPin).arg("input", edge.toPin);
        steps.push_back({{page_, "graph", exec ? tr("Connect the execution pins") : tr("Connect a value"),
            hint.arg("from", from).arg("to", to),
            {Demo::Wire, from, to, exec ? "" : edge.fromPin, exec ? "" : edge.toPin}},
            [self, &expected, &edge] {
                const auto matched = self->matchNodes(expected);
                const auto* a = matched.find(edge.fromNode);
                const auto* b = matched.find(edge.toNode);
                if (!a || !b) return false;
                const fg::Connection link{a->id, edge.fromPin, b->id, edge.toPin};
                return std::ranges::find(matched.graph->connections, link) != matched.graph->connections.end();
            }, open});
    }
    for (const auto& node : expected.nodes) {
        for (const auto& [pin, value] : node.defaults) {
            const auto text = value.toString();
            auto hint = text.ends_with(' ')
                ? tr("On {node}, enter '{value}' for {pin}. Include one space at the end, then press Enter.")
                : tr("On {node}, enter '{value}' for {pin} and press Enter.");
            steps.push_back({{page_, "graph", tr("Set a pin value"),
                hint.arg("node", title(node)).arg("pin", pin).arg("value", text), {Demo::Edit, pin, text}},
                [self, &expected, &node, pin, value] {
                    const auto* actual = self->matchNodes(expected).find(node.id);
                    if (!actual) return false;
                    const auto it = actual->defaults.find(pin);
                    return it != actual->defaults.end() && sameValue(it->second, value);
                }, open});
        }
    }
}

void Practice::addRunSteps(StepList& steps) {
    auto self = shared_from_this();
    if (formProject_) {
        steps.push_back({{page_, "toolbar", tr("Open Preview"), tr("Press F5 or use Preview to open your form."),
            {Demo::Key, tr("Preview"), "F5"}},
            [self] { return self->run_.isAttached(); }, [self] { self->observeRun(); self->watchSink(); }, false});
        steps.push_back({{page_, "toolbar", tr("Try your form"), tr(sample_.tryPreview), previewDemo()},
            [self] { return self->hitSink_; }, {}, false});
        steps.push_back({{page_, "toolbar", tr("Close Preview"), tr("Close the Preview window to return to Logic."),
            {Demo::Click, tr("Preview"), "X"}},
            [self] { return !self->run_.isAttached(); }, {}, false});
    } else {
        steps.push_back({{page_, "output", tr("Run the script"),
            tr("Press F5 and check the result in Output Log."), {Demo::Key, tr("Run the script"), "F5"}},
            [self] { return self->ran_; }, [self] { self->observeRun(); self->ran_ = false; }, false});
    }
    steps.push_back({{page_, "graph", tr("Set a breakpoint"),
        tr("Select the {function} call in the event graph and press F9. A breakpoint marker appears on the node.")
            .arg("function", function_.name), {Demo::Key, function_.name, "F9"}},
        [self] {
            const auto matched = self->matchNodes(self->handler_);
            const auto* node = self->call(matched);
            return node && self->document_.debugger().hasBreakpoint(matched.graph->name, node->id);
        }, [self] { self->focus(self->handler_); }, false});
    if (formProject_) {
        steps.push_back({{page_, "toolbar", tr("Preview with the breakpoint"),
            tr("Press F5 to reopen Preview with the breakpoint set."), {Demo::Key, tr("Preview"), "F5"}},
            [self] { return self->run_.isAttached(); }, {}, false});
    }
    steps.push_back({{page_, "graph", tr("Stop at the breakpoint"),
        formProject_ ? tr(sample_.triggerBreak) : tr("Press F5. Execution will pause at the breakpoint."),
        formProject_ ? previewDemo() : Demo{Demo::Key, tr("Run the script"), "F5"}},
        [self] { return self->reachedCall(); }, {}, false});
    const auto insert = std::ranges::find(handler_.nodes, "map.set", &fg::Node::def);
    if (insert != handler_.nodes.end()) {
        const auto expression = variable_.name + "[\"" + insert->defaults.at("Key").toString() + "\"]";
        const auto value = insert->defaults.at("Value").toString();
        steps.push_back({{page_, "debugger", tr("Inspect a map entry"),
            tr("In the Debugger, type {expression} in Watch and press Enter. Check that the count is {value}.")
                .arg("expression", expression).arg("value", value),
            {Demo::Edit, tr("Watch"), expression}},
            [self, expression, value] {
                return self->reachedCall() && self->editor_.watchValue(expression) == value;
            }, {}, false});
    }
    steps.push_back({{page_, "debugger", tr("Step into the function"),
        tr("In the editor, press F11. The Debugger should show {function} above the event graph in the call stack.")
            .arg("function", function_.name), {Demo::Key, function_.name, "F11"}},
        [self] { return self->run_.state() == RunState::Paused && self->pausedGraph_ == self->function_.name; }, {}, false});
    steps.push_back({{page_, "debugger", tr("Continue execution"),
        formProject_ ? tr("Press F5 in Logic to continue the paused event. You can close Preview after the form updates.")
                     : tr("Press F5 to continue until the script finishes."),
        {Demo::Key, tr("Continue execution"), "F5"}},
        [self] { return self->formProject_ ? self->hitSink_ : self->ran_; },
        [self] { self->ran_ = false; self->watchSink(); }, false});
}

void Practice::observeRun() {
    if (finished_) return;
    finished_ = run_.finished.connect([this](bool ok, const auto&) { ran_ |= ok; });
    paused_ = run_.paused.connect([this](const auto& graph, int node) { pausedGraph_ = graph; pausedNode_ = node; });
    if (formProject_) {
        fired_ = run_.linkFired.connect([this](const auto& graph, int, int, int to) {
            hitSink_ |= graph == watchedGraph_ && to == watchedNode_;
        });
    }
}

void Practice::watchSink() {
    hitSink_ = false;
    const auto matched = matchNodes(handler_);
    watchedGraph_ = matched.graph ? matched.graph->name : "";
    const auto expected = std::ranges::find_if(handler_.nodes, [this](const fg::Node& node) {
        return node.def.starts_with("m:") && std::ranges::none_of(handler_.connections, [&](const auto& link) {
            return link.fromNode == node.id && link.fromPin == "Then";
        });
    });
    const auto* sink = expected == handler_.nodes.end() ? nullptr : matched.find(expected->id);
    watchedNode_ = sink ? sink->id : 0;
}

const fg::Node* Practice::call(const GraphNodes& matched) const {
    const auto expected = std::ranges::find_if(handler_.nodes, [](const auto& node) { return node.def == "func.call"; });
    return expected == handler_.nodes.end() ? nullptr : matched.find(expected->id);
}

bool Practice::reachedCall() const {
    const auto matched = matchNodes(handler_);
    const auto* node = call(matched);
    return node && run_.state() == RunState::Paused && pausedGraph_ == matched.graph->name && pausedNode_ == node->id;
}

void Practice::focus(const fg::Graph& expected) {
    if (const auto* graph = findGraph(expected)) editor_.focusNode(graph->name, 0);
}

const fg::Graph* Practice::findGraph(const fg::Graph& expected) const {
    if (expected.kind == fg::GraphKind::Function) {
        const auto* graph = document_.script().findGraph(expected.name);
        return graph && graph->kind == expected.kind ? graph : nullptr;
    }
    const auto start = std::ranges::find_if(expected.nodes, [](const auto& node) { return node.def.starts_with("event:"); });
    if (start == expected.nodes.end()) return nullptr;
    const auto event = definition(*start);
    for (const auto& graph : document_.script().graphs)
        if (graph.kind == fg::GraphKind::Event && std::ranges::find(graph.nodes, event, &fg::Node::def) != graph.nodes.end())
            return &graph;
    return nullptr;
}

std::string Practice::controlId(std::string_view expected) const {
#ifdef FG_STUDIO_FLOWGUI
    if (expected.starts_with("Action.")) {
        for (const auto& action : solution_["actions"].items())
            if (action["id"].asString() == expected.substr(7))
                return "Action." + actionId(action["settings"]["text"].asString());
    }
    if (form_ && std::ranges::find(sample_.buildControls, expected) != sample_.buildControls.end()) {
        const auto& controls = solution_["layout"]["items"].items();
        const auto control = std::ranges::find_if(controls, [&](const fg::Json& item) { return item["id"].asString() == expected; });
        std::string id;
        form_->forEachControl([&](const auto& item) {
            if (id.empty() && item.name == expected && !originalControls_.contains(item.id) &&
                control != controls.end() && item.control()->type == (*control)["type"].asString())
                id = item.id;
        });
        return id;
    }
#endif
    return std::string(expected);
}

std::string Practice::definition(const fg::Node& node) const {
    const std::string_view id = node.def;
    if (id.starts_with("hostvar:")) return "hostvar:" + controlId(id.substr(8));
    if (id.starts_with("event:")) {
        const auto dot = id.rfind('.');
        if (dot != std::string_view::npos) return "event:" + controlId(id.substr(6, dot - 6)) + std::string(id.substr(dot));
    }
    return node.def;
}

Practice::GraphNodes Practice::matchNodes(const fg::Graph& expected) const {
    GraphNodes matched{findGraph(expected), {}};
    if (!matched.graph) return matched;
    for (const auto& node : expected.nodes) {
        const auto id = definition(node);
        const auto actual = std::ranges::find_if(matched.graph->nodes, [&](const fg::Node& candidate) {
            return candidate.def == id && candidate.prop("name") == node.prop("name") &&
                   candidate.prop("function") == node.prop("function") &&
                   candidate.prop("scope", "global") == node.prop("scope", "global");
        });
        if (actual != matched.graph->nodes.end()) matched.nodes.emplace(node.id, &*actual);
    }
    return matched;
}

}

// Keep the panel tour independent of the current document. A first-time user
// can explore both workspaces before deciding to edit anything.
static void addPanelTour(std::vector<PracticeStep>& steps, bool form) {
    const auto panel = [&](Page page, const char* id, glw::LocalizedText title, glw::LocalizedText text, Demo demo) {
        steps.push_back({{page, id, std::move(title), std::move(text), std::move(demo)}, {}});
    };
    if (form) {
        panel(Page::Designer, "form-canvas", tr("Build a form"),
            tr("Designer shows the form as you build it. Logic is where you decide what happens when someone uses it."),
            {Demo::Click, tr("Form"), tr("Logic")});
        panel(Page::Designer, "form-project", tr("Project"),
            tr("In Project, click a form to open its tab. The star marks the startup form. Use + beside Forms to add a form, or right-click one to change which form opens first."),
            {Demo::Add, tr("Forms"), tr("New Form")});
        panel(Page::Designer, "form-project", tr("Actions"),
            tr("All forms share one Logic graph and its variables. Create an action in Project to let a menu and a toolbar button trigger the same event."),
            {Demo::Add, tr("Actions"), tr("Add action")});
        panel(Page::Designer, "form-palette", tr("Palette"),
            tr("Drag controls from the Palette onto the form. Add a layout to group controls or to arrange them in rows and columns."),
            {Demo::Drag, tr("Button"), tr("Form"), tr("Controls")});
        panel(Page::Designer, "form-inspector", tr("Inspector"),
            tr("Use the Inspector to select controls and layouts. Drag entries in the tree to rearrange them."),
            {Demo::Drag, tr("Button"), tr("Layout"), tr("Inspector")});
        panel(Page::Designer, "form-details", tr("Details"),
            tr("Select an item to edit its properties in Details. Use Edit Logic next to an event to open its handler."),
            {Demo::Click, tr("Clicked"), tr("Edit Logic")});
        panel(Page::Designer, "form-details", tr("Root Layout"),
            tr("Select Root Layout in Inspector to choose this form's theme and window size. Fixed size locks the width and height when the form runs."),
            {Demo::Click, tr("Root Layout"), tr("Window size")});
        panel(Page::Designer, "form-toolbar", tr("Toolbar"),
            tr("The Designer toolbar opens Preview, selects the root layout or removes the selected item."),
            {Demo::Key, tr("Preview"), "F5"});
    }
    const auto page = form ? Page::FormLogic : Page::Script;
    if (form) {
        panel(page, "myScript", tr("Connect controls to Logic"),
            tr("My Script lists the form's controls. Drag a control into the graph and connect it to the Target pin of a compatible node."),
            {Demo::Wire, "Label", "Set Text", "Value", "Target"});
        panel(page, "graph", tr("Work in the graph"),
            tr("Start a graph with a form or control event. Connect its execution output to the nodes that should run when the event occurs."),
            {Demo::Wire, "Clicked", "Print String"});
    } else {
        panel(page, "graph", tr("Work in the graph"),
            tr("An event such as Main starts execution. Right-click empty space to add a node, or drag from a pin to find compatible nodes."),
            {Demo::Search, tr("Right-click"), "Print String"});
        panel(page, "myScript", tr("My Script"),
            tr("Use the plus button in My Script to create variables and functions. Drag an item into the graph to use it."),
            {Demo::Add, tr("Variables"), "Score"});
    }
    panel(page, "details", tr("Details"),
        tr("Select a node to see its properties in Details. Unconnected input pins can take values directly on the node."),
        {Demo::Edit, "String", "Hello!"});
    panel(page, "toolbar", tr("Toolbar"),
        form ? tr("Press F5 or use Preview to run the form. Set a breakpoint in Logic to inspect its execution during Preview.")
             : tr("Use Run or press F5 to start your script. Watch the execution links light up and read messages in the Output Log."),
        {Demo::Key, form ? tr("Preview") : tr("Run the script"), "F5"});
    panel(page, "findResults", tr("Find Results"),
        tr("Search with Ctrl+F. Open a result to jump to its node, or use Find References to see where a variable or function is used."),
        {Demo::Key, tr("Find Results"), "Ctrl+F"});
    panel(page, "compileResults", tr("Compile Results"),
        tr("Errors and warnings appear here as you edit. Open a message to locate the problem in the graph."),
        {Demo::Click, tr("Compile Results"), tr("Node")});
    panel(page, "output", tr("Output Log"),
        tr("Print String sends messages here while the script runs. Use it to check intermediate values."),
        {Demo::Click, "Print String", tr("Output Log")});
    panel(page, "debugger", tr("Debugger"),
        tr("Set a breakpoint on a node from its context menu. When execution pauses, the Debugger shows the call stack and current values."),
        {Demo::Watch, tr("Call Stack"), tr("Watch")});
    panel(page, "profiler", tr("Script Profiler"),
        tr("View > Panels > Script Profiler opens a chart of execution time. Wider blocks take more time. Select a hotspot to locate its node."),
        {Demo::Click, tr("Panels"), tr("Script Profiler")});
    panel(form ? Page::Designer : page, form ? "form-palette" : "myScript", tr("Arrange your panels"),
        tr("Use View > Panels to show or hide panels. If the tab is hidden, click the small handle on the top edge of the panel. Drag the tab to a docking guide and release."),
        {Demo::Panels, form ? tr("Palette") : tr("My Script")});
}

std::vector<Tutorials::PracticeStep> makeIntroduction(glw::Application& app, fged::gl::Studio& editor,
                                                      const flowgui::Form* form) {
    auto& doc = editor.document();
    auto& run = editor.runSession();
    const auto page = form ? Page::FormLogic : Page::Script;
    const auto home = form ? Page::Designer : Page::Script;
    std::vector<PracticeStep> steps;
    addPanelTour(steps, form != nullptr);
    auto event = std::make_shared<std::string>("event:Main");
    // Resolve the nodes again on every check. Editing or undoing can replace the script.
    const auto connected = [&doc, event](auto test) {
        for (const auto& graph : doc.script().graphs) {
            const auto source = std::ranges::find(graph.nodes, *event, &fg::Node::def);
            if (source == graph.nodes.end()) continue;
            for (const auto& edge : graph.connections) {
                if (edge.fromNode != source->id || edge.fromPin != "Then" || edge.toPin != "In") continue;
                const auto* target = graph.findNode(edge.toNode);
                if (target && target->def == "util.print" && test(graph, *target)) return true;
            }
        }
        return false;
    };
#ifdef FG_STUDIO_FLOWGUI
    if (form) {
        auto button = std::make_shared<std::string>();
        auto existing = std::make_shared<std::set<std::string>>();
        form->forEachControl([&](const auto& item) {
            if (item.control()->type == "Button") {
                existing->insert(item.id);
                *button = item.id;
            }
        });
        const auto choose = [button, event](const std::string& id) {
            *button = id;
            *event = "event:" + id + ".Clicked";
        };
        choose(*button);
        steps.push_back({{home, "form-palette", tr("Build a form"), tr("Drag a Button from Palette onto the form."),
            {Demo::Drag, tr("Button"), tr("Form"), tr("Controls")}},
            [form, existing, choose] {
                bool added = false;
                form->forEachControl([&](const auto& item) {
                    if (item.control()->type == "Button" && !existing->contains(item.id)) {
                        choose(item.id);
                        added = true;
                    }
                });
                return added;
            }});
        steps.push_back({{home, "form-details", tr("Set the display text"),
            tr("Set Text to '{text}' in Details.").arg("text", "Hello!"), {Demo::Edit, tr("Text"), "Hello!"}},
            [form, button] { const auto* item = form->find(*button); return item && item->title == "Hello!"; }});
        steps.push_back({{home, "form-details", tr("Create an event handler"),
            tr("Select the button. In Details, click Edit Logic beside Clicked."), {Demo::Click, tr("Clicked"), tr("Edit Logic")}},
            [&doc, event] {
                return std::ranges::any_of(doc.script().graphs, [&](const auto& graph) {
                    return std::ranges::find(graph.nodes, *event, &fg::Node::def) != graph.nodes.end();
                });
            }});
        steps.push_back({{page, "graph", tr("Respond to events"),
            tr("Drag from the white output of Clicked to empty space. Choose Print String under Utilities."),
            {Demo::Wire, "Clicked", "Print String"}},
            [connected] { return connected([](const auto&, const auto&) { return true; }); }});
    }
#endif
    steps.push_back({{page, "graph", tr("Edit a node"),
        tr("On Print String, click the String input, type Hello! and press Enter."),
        {Demo::Edit, "String", "Hello!"}},
        [connected] {
            return connected([](const auto&, const fg::Node& node) {
                const auto value = node.defaults.find("String");
                return value != node.defaults.end() && value->second.isString() && value->second.str() == "Hello!";
            });
        }});
    if (form) {
        struct Preview {
            fged::core::RunSession& session;
            int connection = 0;
            bool clicked = false;
            explicit Preview(fged::core::RunSession& session) : session(session) {}
            ~Preview() { session.linkFired.disconnect(connection); }
        };
        auto preview = std::make_shared<Preview>(run);
        preview->connection = run.linkFired.connect([weak = std::weak_ptr(preview), connected](const auto& name, int, int, int to) {
            if (const auto state = weak.lock(); state && !state->clicked) {
                state->clicked = connected([&](const auto& graph, const auto& node) { return graph.name == name && node.id == to; });
            }
        });
        steps.push_back({{page, "toolbar", tr("Preview and debug the form"),
            tr("Press F5 to open Preview. Click Hello! in the preview window, then close it."),
            {Demo::Click, tr("Preview"), "Hello!"}},
            [&run, preview] { return run.isAttached() || preview->clicked; }});
        steps.push_back({{page, "output", tr("Output Log"),
            tr("Click Hello! in Preview and check the Output Log. Close Preview to continue."),
            {Demo::Click, "Hello!", tr("Output Log")}},
            [&run, preview] { return preview->clicked && !run.isAttached(); }});
    } else {
        steps.push_back({{page, "myScript", tr("Create a variable"),
            tr("Click + on Variables in My Script and name the new variable {name}.").arg("name", "Score"),
            {Demo::Add, tr("Variables"), "Score"}}, [&doc] { return doc.script().findVariable("Score") != nullptr; }});
        steps.push_back({{page, "graph", tr("Set a breakpoint"),
            tr("Select Print String and press F9. A breakpoint marker appears on the node."),
            {Demo::Key, "Print String", "F9"}},
            [connected, &doc] {
                return connected([&doc](const auto& graph, const auto& node) {
                    return doc.debugger().hasBreakpoint(graph.name, node.id);
                });
            }});
        steps.push_back({{page, "toolbar", tr("Stop at the breakpoint"),
            tr("Press F5. Execution will pause at the breakpoint."), {Demo::Key, tr("Run the script"), "F5"}},
            [&run] { return run.state() == RunState::Paused; }});
        steps.push_back({{page, "debugger", tr("Continue execution"),
            tr("Press F5 to continue until the script finishes."), {Demo::Key, tr("Continue execution"), "F5"}},
            [&run] { return !run.isActive(); }});
    }
    auto appearance = [&app] { return std::tuple{app.style(), app.colorScheme(), app.followsSystemColors()}; };
    auto before = std::make_shared<decltype(appearance())>(appearance());
    steps.push_back({{home, "", tr("Change the theme"),
        tr("Open View > Colors or View > Style and choose a different option. You can switch back at any time."),
        {Demo::Click, tr("View"), tr("Colors")}},
        [appearance, before] { return appearance() != *before; }, [appearance, before] { *before = appearance(); }});
    steps.push_back({{home, "", tr("Tutorial Samples"),
        tr("Help > Tutorial Samples offers five guided projects. Each exercise waits for you to complete the step."),
        {Demo::Click, tr("Tutorial Samples"), "Click Counter"}}, {}});
    return steps;
}

std::vector<Tutorials::PracticeStep> makePractice(const TutorialSample& sample, fged::gl::Studio& editor,
                                                const flowgui::Form* form) {
    return std::make_shared<Practice>(sample, editor, form)->steps();
}
}
