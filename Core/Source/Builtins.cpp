// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <FlowGraph/Builtins.hpp>
#include <FlowGraph/Script.hpp>
#include <FlowGraph/Vm.hpp>

#include "BuiltinNodes.hpp"
#include "Unicode.hpp"
#include <FlowGraph/AdvancedPins.hpp>

#include <algorithm>
#include <cmath>
#include <random>
#include <limits>

namespace fg {

void builtins::configureConcat(NodeDef& d) {
    const bool bytes = d.id == "fn:Bytes.Concat";
    variadic(d, bytes ? "bytes" : "string");
    if (!bytes) {
        d.pins.push_back(advanced(dataIn("Separator", "string", Value(""))));
        d.pins.push_back(advanced(dataIn("Skip Empty", "bool", Value(false))));
        d.pins.push_back(advanced(dataIn("New Line", "bool", false)));
        d.pins.back().doc = "Use a line break (LF) between parts instead of Separator.";
        d.keywords += " newline line break multiline";
    }
    d.run = [bytes](NodeCtx& c) {
        const size_t count = c.inputCount() - (bytes ? 0 : 3);
        const bool skip = !bytes && c.inBool(count + 1);
        const bool newline = !bytes && c.inBool(count + 2);
        std::string out;
        bool first = true;
        for (size_t i = 0; i < count; ++i) {
            if (bytes) {
                out.append(c.in(i).bytes().view());
            } else {
                const auto& part = c.in(i).str();
                if (skip && part.empty()) continue;
                if (!first) {
                    if (newline) out += '\n';
                    else out += c.in(count).str();
                }
                out += part;
                first = false;
            }
        }
        c.out(0, bytes ? Value(Bytes(std::move(out))) : Value(std::move(out)));
    };
}

namespace {

// ------------------------------------------------------------------ helpers
using builtins::flowNode;
using builtins::pureNode;

NodeDef execNode(std::string id, std::string title, std::string category) {
    NodeDef d;
    d.id = std::move(id);
    d.title = std::move(title);
    d.category = std::move(category);
    d.pins.push_back(execIn());
    d.pins.push_back(execOut());
    return d;
}

ArrayData& arrayArg(NodeCtx& c, size_t i) {
    auto* a = c.in(i).arrayPtr();
    if (!a) c.error("array is null");
    return *a;
}
MapData& mapArg(NodeCtx& c, size_t i) {
    auto* m = c.in(i).mapPtr();
    if (!m) c.error("map is null");
    return *m;
}
int64_t checkIndex(NodeCtx& c, int64_t idx, size_t size, bool allowEnd = false) {
    if (idx < 0 || static_cast<size_t>(idx) > size || (!allowEnd && static_cast<size_t>(idx) == size))
        c.error("index " + std::to_string(idx) + " is out of range (size " + std::to_string(size) + ")");
    return idx;
}

// Value of a Count setting of a node (NodeDef::settings), clamped to its range.
int countSetting(const Node& n, const NodeSetting& s) {
    int v = 0;
    try { v = std::stoi(n.prop(s.key, s.def)); } catch (...) { try { v = std::stoi(s.def); } catch (...) {} }
    return std::clamp(v, s.min, s.max);
}
NodeSetting countOption(std::string key, std::string label, int def, int min, int max, std::string doc = {}) {
    NodeSetting s;
    s.key = std::move(key);
    s.label = std::move(label);
    s.doc = std::move(doc);
    s.kind = NodeSetting::Kind::Count;
    s.def = std::to_string(def);
    s.min = min;
    s.max = max;
    return s;
}
// The lines of a Lines setting: empty lines and repeated ones are dropped (they would make pins with the same name).
std::vector<std::string> linesSetting(const Node& n, const NodeSetting& s, const std::vector<std::string>& reserved = {}) {
    std::vector<std::string> out;
    const std::string text = n.prop(s.key, s.def);
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && std::find(out.begin(), out.end(), line) == out.end() && std::find(reserved.begin(), reserved.end(), line) == reserved.end())
            out.push_back(std::move(line));
        start = end + 1;
    }
    return out;
}

// The generator of the instance that runs the script (Instance::random); outside of a run (a host calling the function) one per thread.
std::mt19937_64& rng() {
    if (Instance* inst = currentInstance()) return inst->random();
    static thread_local std::mt19937_64 g{std::random_device{}()};
    return g;
}

PinDef variablePin(bool isSet, const std::string& type, bool isConst = false) {
    if (isSet) return dataIn("Value", type);
    auto pin = dataOut("Value", type);
    pin.byRef = true;
    pin.isConst = isConst;
    return pin;
}

PinDef variablePin(bool isSet, const Node& n, const NodeBuildCtx& c) {
    const std::string name = n.prop("name"), scope = n.prop("scope");
    if (c.graph) {
        if (scope.empty() || scope == "local")
            if (auto* l = c.graph->findLocal(name)) return variablePin(isSet, l->type);
        if (scope.empty() || scope == "param")
            for (auto& p : c.graph->inputs)
                if (p.name == name) return variablePin(isSet, p.type, p.isConst);
    }
    if (c.script && (scope.empty() || scope == "global"))
        if (auto* v = c.script->findVariable(name)) return variablePin(isSet, v->type);
    return variablePin(isSet, "any");
}

void signaturePins(const Graph& g, std::vector<PinDef>& pins) {
    for (auto& p : g.inputs) {
        PinDef d = dataIn(p.name, p.type, p.def);
        d.byRef = p.byRef;
        d.isConst = p.isConst;
        pins.push_back(std::move(d));
    }
    for (auto& p : g.outputs) pins.push_back(dataOut(p.name, p.type));
}

// ------------------------------------------------------------------ script level nodes
void registerScriptNodes(Registry& r) {
    {
        NodeDef d;
        d.id = "func.entry";
        d.title = "Function Entry";
        d.category = "Functions";
        d.style = NodeStyle::Event;
        d.op = NodeOp::FunctionEntry;
        d.functionGraphOnly = true;
        d.userCreatable = false;
        d.pins.push_back(execOut());
        d.dynamicPins = [](const Node&, const NodeBuildCtx& c, std::vector<PinDef>& pins) {
            if (!c.graph) return;
            for (auto& p : c.graph->inputs) {
                PinDef pd = dataOut(p.name, p.type);
                pd.byRef = p.byRef;
                pd.isConst = p.isConst;
                pins.push_back(std::move(pd));
            }
        };
        r.addNode(std::move(d));
    }
    {
        NodeDef d;
        d.id = "func.return";
        d.title = "Return";
        d.category = "Functions";
        d.style = NodeStyle::Flow;
        d.op = NodeOp::Return;
        d.functionGraphOnly = true;
        d.pins.push_back(execIn());
        d.dynamicPins = [](const Node&, const NodeBuildCtx& c, std::vector<PinDef>& pins) {
            if (!c.graph) return;
            for (auto& p : c.graph->outputs) pins.push_back(dataIn(p.name, p.type, p.def));
        };
        r.addNode(std::move(d));
    }
    {
        NodeDef d;
        d.id = "func.call";
        d.title = "Call Function";
        d.category = "Functions";
        d.op = NodeOp::CallFunction;
        d.pins.push_back(execIn());
        d.pins.push_back(execOut());
        d.dynamicPins = [](const Node& n, const NodeBuildCtx& c, std::vector<PinDef>& pins) {
            if (!c.script) return;
            if (auto* g = c.script->findGraph(n.prop("function")))
                if (g->kind == GraphKind::Function) signaturePins(*g, pins);
        };
        d.expand = [](const NodeBuildCtx& c, std::vector<NodeTemplate>& out) {
            if (!c.script) return;
            for (auto& g : c.script->graphs) {
                if (g.kind != GraphKind::Function) continue;
                NodeTemplate t;
                t.defId = "func.call";
                t.props["function"] = g.name;
                t.title = g.name;
                t.category = "Functions";
                t.doc = g.doc;
                t.pins.push_back(execIn());
                t.pins.push_back(execOut());
                signaturePins(g, t.pins);
                out.push_back(std::move(t));
            }
        };
        r.addNode(std::move(d));
    }
    for (bool isSet : {false, true}) {
        NodeDef d;
        d.id = isSet ? "var.set" : "var.get";
        d.title = isSet ? "Set Variable" : "Get Variable";
        d.category = "Variables";
        d.style = NodeStyle::Variable;
        d.op = isSet ? NodeOp::SetVariable : NodeOp::GetVariable;
        d.pure = !isSet;
        if (isSet) {
            d.pins.push_back(execIn());
            d.pins.push_back(execOut());
        }
        d.dynamicPins = [isSet](const Node& n, const NodeBuildCtx& c, std::vector<PinDef>& pins) {
            pins.push_back(variablePin(isSet, n, c));
        };
        d.expand = [isSet](const NodeBuildCtx& c, std::vector<NodeTemplate>& out) {
            auto add = [&](const std::string& name, const std::string& type, const std::string& scope, const std::string& cat, bool isConst = false) {
                NodeTemplate t;
                t.defId = isSet ? "var.set" : "var.get";
                t.props["name"] = name;
                t.props["scope"] = scope;
                t.title = (isSet ? "Set " : "Get ") + name;
                t.category = cat;
                t.keywords = "variable " + name;
                t.style = NodeStyle::Variable;
                if (isSet) { t.pins.push_back(execIn()); t.pins.push_back(execOut()); }
                t.pins.push_back(variablePin(isSet, type, isConst));
                out.push_back(std::move(t));
            };
            if (!c.script) return;
            for (auto& v : c.script->variables) add(v.name, v.type, "global", "Variables");
            if (c.graph) {
                for (auto& v : c.graph->locals) add(v.name, v.type, "local", "Local Variables");
                for (auto& p : c.graph->inputs)
                    if (!(isSet && p.isConst)) add(p.name, p.type, "param", "Parameters", p.isConst);
            }
        };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = pureNode("reroute", "Reroute", "Utilities");
        d.style = NodeStyle::Reroute;
        d.op = NodeOp::Reroute;
        d.userCreatable = false;
        d.aliasesFirstInput = true;
        d.typeParams.push_back({"T", {}, "any"});
        d.pins.push_back(reads(dataIn("In", "T")));
        d.pins.push_back(aliases(dataOut("Out", "T")));
        r.addNode(std::move(d));
    }
}

// ------------------------------------------------------------------ flow control
void registerFlow(Registry& r) {
    {
        NodeDef d = flowNode("flow.branch", "Branch", "Flow");
        d.intrinsic = Intrinsic::Branch;
        d.keywords = "if else condition";
        d.pins = {execIn(), dataIn("Condition", "bool", Value(false)), execOut("True"), execOut("False")};
        d.run = [](NodeCtx& c) { c.next(c.inBool(0) ? 0 : 1); };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = flowNode("flow.sequence", "Sequence", "Flow");
        d.keywords = "then order";
        d.pins = {execIn(), advanced(dataIn("Reverse Order", "bool", false))};
        d.settings = {countOption("count", "Output pins", 2, 1, 32)};
        d.dynamicPins = [s = d.settings[0]](const Node& n, const NodeBuildCtx&, std::vector<PinDef>& pins) {
            const int count = countSetting(n, s);
            for (int i = 0; i < count; ++i) pins.push_back(execOut("Then " + std::to_string(i)));
        };
        d.run = [](NodeCtx& c) {
            if (!c.resumed()) c.aux() = Value(c.inBool(0));
            const int64_t i = c.resumed() ? c.state() + 1 : 0;
            const auto outputs = c.node().execOut.size();
            if (static_cast<size_t>(i) < outputs) {
                c.state() = i;
                c.call(c.aux().toBool() ? outputs - 1 - static_cast<size_t>(i) : static_cast<size_t>(i));
            } else c.end();
        };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = flowNode("flow.for", "For Loop", "Flow");
        d.intrinsic = Intrinsic::For;
        d.keywords = "loop repeat for";
        d.breakPin = 0;                                    // Break continues with "Completed"
        d.doc = "Step can be negative. Last is excluded unless Include Last is enabled.";
        d.pins = {execIn(), dataIn("First", "int", Value(0)), dataIn("Last", "int", Value(10)),
                  advanced(dataIn("Step", "int", 1)), advanced(dataIn("Include Last", "bool", false)), execOut("Completed"), execOut("Loop Body"),
                  dataOut("Index", "int")};
        d.pins[1].doc = "First index (included)";
        d.pins[2].doc = "Stop index (excluded by default)";
        d.run = [](NodeCtx& c) {
            const int64_t step = c.inInt(2), last = c.inInt(1);
            if (!step) c.error("For Loop requires a nonzero Step.");
            if (c.resumed() && ((step > 0 && c.state() > std::numeric_limits<int64_t>::max() - step) ||
                                (step < 0 && c.state() < std::numeric_limits<int64_t>::min() - step))) {
                c.next(0);
                return;
            }
            const int64_t i = c.resumed() ? c.state() + step : c.inInt(0);
            if ((step > 0 ? i < last : i > last) || (c.inBool(3) && i == last)) {
                c.state() = i;
                c.out(0, Value(i));
                c.call(1);
            } else c.next(0);
        };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = flowNode("flow.foreach", "For Each", "Flow");
        d.intrinsic = Intrinsic::ForEach;
        d.keywords = "loop array iterate reverse descending";
        d.doc = "Runs the loop body for every element of the array: from the first to the last, or from the last to the first when "
                "Descending is set (read when the loop starts). Index is the position of the element in the array.";
        d.breakPin = 0;
        d.typeParams.push_back({"T", {}, "int"});
        d.pins = {execIn(), reads(dataIn("Array", "array<T>")), dataIn("Descending", "bool", Value(false)),
                  advanced(dataIn("Start", "int", 0)), advanced(dataIn("Count", "int", -1)),
                  execOut("Completed"), execOut("Loop Body"), aliases(dataOut("Element", "T")), dataOut("Index", "int")};
        d.pins[2].doc = "From the last element to the first";
        // Start skips elements in traversal order. Read the bounds once, even
        // if the loop modifies the array. Keep the original indices.
        struct Range { bool descending; int64_t remaining; };
        d.run = [](NodeCtx& c) {
            auto* a = c.in(0).arrayPtr();
            const int64_t size = a ? static_cast<int64_t>(a->items.size()) : 0;
            if (!c.resumed()) c.native() = std::make_shared<Range>(Range{c.inBool(1), c.inInt(3)});
            auto& range = *static_cast<Range*>(c.native().get());
            const auto skip = std::clamp<int64_t>(c.inInt(2), 0, size);
            const int64_t i = range.descending ? (c.resumed() ? std::min(c.state() - 1, size - 1) : size - 1 - skip)
                                               : (c.resumed() ? c.state() + 1 : skip);
            if (range.remaining != 0 && i >= 0 && i < size) {
                if (range.remaining > 0) --range.remaining;
                c.state() = i;
                c.out(0, a->items[static_cast<size_t>(i)]);
                c.out(1, Value(i));
                c.call(1);
            } else c.next(0);
        };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = flowNode("flow.while", "While Loop", "Flow");
        d.intrinsic = Intrinsic::While;
        d.keywords = "loop while";
        d.breakPin = 0;
        d.pins = {execIn(), dataIn("Condition", "bool", Value(false)), execOut("Completed"), execOut("Loop Body")};
        d.run = [](NodeCtx& c) {
            if (c.inBool(0)) c.call(1);
            else c.next(0);
        };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = flowNode("flow.break", "Break", "Flow");
        d.keywords = "stop exit loop";
        d.pins = {execIn()};
        d.run = [](NodeCtx& c) { c.breakLoop(); };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = execNode("flow.delay", "Delay", "Flow");
        d.style = NodeStyle::Flow;
        d.keywords = "wait sleep latent";
        d.waits = true;
        d.pins.push_back(dataIn("Duration", "float", Value(1.0)));
        enum class TimeUnit { Seconds, Milliseconds, Minutes };
        r.registerEnum<TimeUnit>("TimeUnit").value("Seconds", TimeUnit::Seconds)
            .value("Milliseconds", TimeUnit::Milliseconds).value("Minutes", TimeUnit::Minutes);
        d.pins.push_back(advanced(dataIn("Time Unit", "TimeUnit", 0)));
        d.run = [](NodeCtx& c) {
            const auto unit = static_cast<TimeUnit>(c.inInt(1));
            const double duration = c.inFloat(0);
            c.wait(unit == TimeUnit::Milliseconds ? duration / 1000 : unit == TimeUnit::Minutes ? duration * 60 : duration);
        };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = pureNode("flow.select", "Select", "Flow");
        d.keywords = "ternary choose if";
        d.typeParams.push_back({"T", {}, "int"});
        d.pins = {dataIn("Condition", "bool", Value(false)), reads(dataIn("A", "T")), reads(dataIn("B", "T")), aliases(dataOut("Result", "T"))};
        d.run = [](NodeCtx& c) { c.out(0, c.inBool(0) ? c.in(1) : c.in(2)); };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = flowNode("flow.foreachmap", "For Each Entry", "Flow");
        d.keywords = "loop map dictionary iterate key value reverse descending";
        d.doc = "Runs the loop body for every entry of the map, in key order (from the greatest key to the smallest when Descending "
                "is set; read when the loop starts).";
        d.breakPin = 0;
        d.typeParams.push_back({"K", {}, "string"});
        d.typeParams.push_back({"V", {}, "int"});
        d.pins = {execIn(), reads(dataIn("Map", "map<K,V>")), dataIn("Descending", "bool", Value(false)), execOut("Completed"), execOut("Loop Body"),
                  dataOut("Key", "K"), aliases(dataOut("Value", "V"))};
        d.pins[2].doc = "From the greatest key to the smallest";
        // The key of the current entry is kept in aux(): the next one is found from it (a changed map is still walked in key order);
        // state() is the direction (1 = descending), taken when the loop starts.
        d.run = [](NodeCtx& c) {
            auto* m = c.in(0).mapPtr();
            if (!m) { c.next(0); return; }
            const bool desc = c.resumed() ? c.state() != 0 : c.inBool(1);
            auto& items = m->items;
            auto it = items.end();
            if (!desc) it = c.resumed() ? items.upper_bound(c.aux()) : items.begin();
            else {
                auto below = c.resumed() ? items.lower_bound(c.aux()) : items.end();      // the entries before it have smaller keys
                if (below != items.begin()) it = std::prev(below);
            }
            if (it == items.end()) { c.next(0); return; }
            c.state() = desc ? 1 : 0;
            c.aux() = it->first;
            c.out(0, it->first);
            c.out(1, it->second);
            c.call(1);
        };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = flowNode("flow.switch.int", "Switch on Int", "Flow|Switch");
        d.keywords = "switch case select int";
        d.doc = "Continues with the output named by Selection; Default when there is none.";
        d.settings = {countOption("count", "Cases", 2, 1, 64, "Outputs 0 .. Cases - 1")};
        d.pins = {execIn(), dataIn("Selection", "int", Value(0))};
        d.dynamicPins = [s = d.settings[0]](const Node& n, const NodeBuildCtx&, std::vector<PinDef>& pins) {
            const int count = countSetting(n, s);
            for (int i = 0; i < count; ++i) pins.push_back(execOut(std::to_string(i)));
            pins.push_back(execOut("Default"));
        };
        d.run = [](NodeCtx& c) {
            const int64_t v = c.inInt(0);
            const size_t cases = c.node().execOut.size() - 1;
            c.next(v >= 0 && static_cast<uint64_t>(v) < cases ? static_cast<size_t>(v) : cases);
        };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = flowNode("flow.switch.string", "Switch on String", "Flow|Switch");
        d.keywords = "switch case select string";
        d.doc = "Continues with the output whose name is Selection (case sensitive); Default when there is none.";
        NodeSetting cases;
        cases.key = "cases";
        cases.label = "Cases";
        cases.kind = NodeSetting::Kind::Lines;
        cases.def = "A\nB";
        cases.doc = "One case per line";
        d.settings = {cases};
        d.pins = {execIn(), dataIn("Selection", "string", Value("")), advanced(dataIn("Ignore Case", "bool", false))};
        d.dynamicPins = [cases](const Node& n, const NodeBuildCtx&, std::vector<PinDef>& pins) {
            for (auto& line : linesSetting(n, cases, {"Default"})) pins.push_back(execOut(line));   // a case "Default" is the Default output
            pins.push_back(execOut("Default"));
        };
        d.run = [](NodeCtx& c) {
            const bool fold = c.inBool(1);
            const auto value = c.inString(0);
            const auto key = fold ? unicode::convert(value, unicode::Case::Fold) : value;
            const CompiledNode& n = c.node();
            const size_t cases = n.execOut.size() - 1;
            for (size_t i = 0; i < cases; ++i) {
                const auto& name = n.pins[static_cast<size_t>(n.execOut[i])].name;
                if (fold ? unicode::convert(name, unicode::Case::Fold) == key : name == key) { c.next(i); return; }
            }
            c.next(cases);
        };
        r.addNode(std::move(d));
    }
    {
        // One palette entry per enum of the application ("Switch on Mood"); the node keeps the enum's name in props["enum"].
        NodeDef d = flowNode("flow.switch.enum", "Switch on Enum", "Flow|Switch");
        d.keywords = "switch case select enum";
        d.doc = "Continues with the output of the value of Selection.";
        d.pins = {execIn()};
        d.dynamicPins = [](const Node& n, const NodeBuildCtx& c, std::vector<PinDef>& pins) {
            const std::string name = n.prop("enum");
            const TypeDesc* t = c.reg.findType(name);
            if (!t || !t->isEnum()) return;
            pins.push_back(dataIn("Selection", name, Value(t->enumValues.empty() ? int64_t(0) : t->enumValues.front().value)));
            for (auto& v : t->enumValues) pins.push_back(execOut(v.name));
        };
        d.expand = [](const NodeBuildCtx& c, std::vector<NodeTemplate>& out) {
            for (const TypeDesc* t : c.reg.types()) {
                if (!t->isEnum()) continue;
                NodeTemplate tp;
                tp.defId = "flow.switch.enum";
                tp.props["enum"] = t->name;
                tp.title = "Switch on " + t->name;
                tp.keywords = "switch case select enum " + t->name;
                tp.pins = {execIn(), dataIn("Selection", t->name)};
                for (auto& v : t->enumValues) tp.pins.push_back(execOut(v.name));
                out.push_back(std::move(tp));
            }
        };
        d.run = [](NodeCtx& c) {
            const CompiledNode& n = c.node();
            if (n.dataIn.empty()) c.error("unknown enum '" + n.prop("enum") + "'");
            const TypeDesc* t = n.pins[static_cast<size_t>(n.dataIn[0])].type;
            const int64_t v = c.inInt(0);
            for (size_t i = 0; t && i < t->enumValues.size() && i < n.execOut.size(); ++i)
                if (t->enumValues[i].value == v) { c.next(i); return; }
            c.error(std::to_string(v) + " is not a value of " + (t ? t->name : std::string("the enum")));
        };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = flowNode("flow.doonce", "Do Once", "Flow");
        d.keywords = "once single first";
        d.doc = "Lets the execution through the first time only, until Reset. Remembered for the life of the script instance.";
        d.pins = {execIn(), execIn("Reset"), dataIn("Start Closed", "bool", Value(false)), execOut("Completed")};
        d.run = [](NodeCtx& c) {
            Value& done = c.nodeState();
            if (done.isNull()) done = Value(c.inBool(0));
            if (c.entryPin() == 1) { done = Value(false); c.end(); return; }
            if (done.toBool()) { c.end(); return; }
            done = Value(true);
            c.next(0);
        };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = flowNode("flow.gate", "Gate", "Flow");
        d.keywords = "gate open close toggle";
        d.doc = "Enter goes on to Exit while the gate is open. Open, Close and Toggle change it. Remembered for the life of the script instance.";
        d.pins = {execIn("Enter"), execIn("Open"), execIn("Close"), execIn("Toggle"), dataIn("Start Closed", "bool", Value(false)), execOut("Exit")};
        d.run = [](NodeCtx& c) {
            Value& open = c.nodeState();
            if (open.isNull()) open = Value(!c.inBool(0));
            switch (c.entryPin()) {
            case 0:
                if (open.toBool()) c.next(0);
                else c.end();
                return;
            case 1: open = Value(true); break;
            case 2: open = Value(false); break;
            default: open = Value(!open.toBool()); break;
            }
            c.end();
        };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = flowNode("flow.flipflop", "Flip Flop", "Flow");
        d.keywords = "flip flop toggle alternate";
        d.doc = "Goes on with A, then B, then A again... Remembered for the life of the script instance.";
        d.pins = {execIn(), advanced(execIn("Reset")), execOut("A"), execOut("B"), dataOut("Is A", "bool")};
        d.run = [](NodeCtx& c) {
            Value& wasA = c.nodeState();
            if (c.entryPin() == 1) { wasA = Value(); c.end(); return; }
            const bool isA = wasA.isNull() || !wasA.toBool();
            wasA = Value(isA);
            c.out(0, Value(isA));
            c.next(isA ? 0 : 1);
        };
        r.addNode(std::move(d));
    }
    {
        r.registerEnum<LogLevel>("LogLevel").value("Info", LogLevel::Info)
            .value("Warning", LogLevel::Warning).value("Error", LogLevel::Error);
        NodeDef d = execNode("util.print", "Print String", "Utilities");
        d.keywords = "log debug output print error warning";
        d.printsAnything = true;
        d.pins.push_back(dataIn("String", "string", Value("Hello")));
        d.pins.push_back(advanced(dataIn("Level", "LogLevel", 0)));
        d.pins.push_back(advanced(dataIn("Category", "string", "")));
        d.pins.push_back(advanced(dataIn("Enabled", "bool", true)));
        d.run = [](NodeCtx& c) {
            if (!c.inBool(3)) return;
            const auto level = static_cast<LogLevel>(c.inInt(1));
            const auto category = c.inString(2);
            c.log(level, category.empty() ? c.inString(0) : "[" + category + "] " + c.inString(0));
        };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = execNode("util.warn", "Print Warning", "Utilities");
        d.deprecation = {"0.9.0", "Use Print String with Level set to Warning."};
        d.pins.push_back(dataIn("String", "string", Value("Warning")));
        d.run = [](NodeCtx& c) { c.log(LogLevel::Warning, c.inString(0)); };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = execNode("util.error", "Print Error", "Utilities");
        d.deprecation = {"0.9.0", "Use Print String with Level set to Error."};
        d.keywords = "log error output fail";
        d.doc = "Writes the text to the log as an error (red in the Output Log, on stderr in flow). The script goes on: it does not fail.";
        d.pins.push_back(dataIn("String", "string", Value("Error")));
        d.run = [](NodeCtx& c) { c.log(LogLevel::Error, c.inString(0)); };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = pureNode("util.isvalid", "Is Valid", "Utilities");
        d.pins = {dataIn("Object", "any"), dataOut("Valid", "bool")};
        d.run = [](NodeCtx& c) { c.out(0, Value(c.in(0).objectPtr() != nullptr)); };
        r.addNode(std::move(d));
    }
}

// ------------------------------------------------------------------ math / logic
void registerMath(Registry& r) {
    auto numeric = [](NodeDef& d) { d.typeParams.push_back({"T", {"int", "float"}, "int"}); };
    auto binary = [&](const char* id, Intrinsic fast, const char* title, const char* kw, auto opInt, auto opFloat) {
        NodeDef d = pureNode(id, title, "Math");
        d.intrinsic = fast;
        d.keywords = kw;
        numeric(d);
        d.pins = {dataIn("A", "T", Value(0)), dataIn("B", "T", Value(0)), dataOut("Result", "T")};
        if (fast == Intrinsic::Add || fast == Intrinsic::Mul || fast == Intrinsic::Min || fast == Intrinsic::Max)
            builtins::variadic(d, "T", Value(fast == Intrinsic::Mul ? 1 : 0));
        d.run = [opInt, opFloat](NodeCtx& c) {
            Value result = c.in(0);
            for (size_t i = 1; i < c.inputCount(); ++i) {
                const auto& next = c.in(i);
                result = result.isInt() && next.isInt() ? Value(opInt(c, result.toInt(), next.toInt()))
                                                       : Value(opFloat(result.toFloat(), next.toFloat()));
            }
            c.out(0, std::move(result));
        };
        r.addNode(std::move(d));
    };
    for (bool increment : {true, false}) {
        NodeDef d = execNode(increment ? "math.increment" : "math.decrement", increment ? "++" : "--", "Math");
        numeric(d);
        d.keywords = increment ? "increment increase add one" : "decrement decrease subtract one";
        d.doc = increment ? "Increments a writable numeric variable or function parameter and returns its new value."
                          : "Decrements a writable numeric variable or function parameter and returns its new value.";
        auto variable = dataIn("Value", "T");
        variable.byRef = true;
        d.pins.push_back(variable);
        d.pins.push_back(advanced(dataIn("Step", "T", 1)));
        d.pins.push_back(advanced(dataIn("Return Previous Value", "bool", false)));
        d.pins.push_back(dataOut("Result", "T"));
        d.run = [increment](NodeCtx& c) {
            Value& v = c.variableInput(0);
            const auto before = v;
            if (v.isInt()) {
                v = Value(increment ? addInt(v.toInt(), c.inInt(1)) : subInt(v.toInt(), c.inInt(1)));
            } else v = Value(increment ? v.toFloat() + c.inFloat(1) : v.toFloat() - c.inFloat(1));
            c.out(0, c.inBool(2) ? before : v);
        };
        r.addNode(std::move(d));
    }
    binary("math.add", Intrinsic::Add, "Add", "+ plus sum", [](NodeCtx&, int64_t a, int64_t b) { return addInt(a, b); }, [](double a, double b) { return a + b; });
    binary("math.sub", Intrinsic::Sub, "Subtract", "- minus", [](NodeCtx&, int64_t a, int64_t b) { return subInt(a, b); }, [](double a, double b) { return a - b; });
    binary("math.mul", Intrinsic::Mul, "Multiply", "* times", [](NodeCtx&, int64_t a, int64_t b) { return mulInt(a, b); }, [](double a, double b) { return a * b; });
    binary("math.div", Intrinsic::Div, "Divide", "/ over",
           [](NodeCtx& c, int64_t a, int64_t b) -> int64_t { if (b == 0) c.error("division by zero"); return divideInt(a, b); },
           [](double a, double b) { return a / b; });
    binary("math.mod", Intrinsic::Mod, "Modulo", "% remainder",
           [](NodeCtx& c, int64_t a, int64_t b) -> int64_t { if (b == 0) c.error("division by zero"); return moduloInt(a, b); },
           [](double a, double b) { return std::fmod(a, b); });
    binary("math.min", Intrinsic::Min, "Min", "smaller", [](NodeCtx&, int64_t a, int64_t b) { return std::min(a, b); }, [](double a, double b) { return std::min(a, b); });
    binary("math.max", Intrinsic::Max, "Max", "larger", [](NodeCtx&, int64_t a, int64_t b) { return std::max(a, b); }, [](double a, double b) { return std::max(a, b); });
    {
        NodeDef d = pureNode("math.abs", "Abs", "Math");
        numeric(d);
        d.pins = {dataIn("Value", "T", Value(0)), dataOut("Result", "T")};
        d.run = [](NodeCtx& c) {
            const Value& a = c.in(0);
            c.out(0, a.isInt() ? Value(a.toInt() < 0 ? negInt(a.toInt()) : a.toInt()) : Value(std::fabs(a.toFloat())));
        };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = pureNode("math.neg", "Negate", "Math");
        numeric(d);
        d.pins = {dataIn("Value", "T", Value(0)), dataOut("Result", "T")};
        d.run = [](NodeCtx& c) {
            const Value& a = c.in(0);
            c.out(0, a.isInt() ? Value(negInt(a.toInt())) : Value(-a.toFloat()));
        };
        r.addNode(std::move(d));
    }
    {
        NodeDef d = pureNode("math.clamp", "Clamp", "Math");
        numeric(d);
        d.pins = {dataIn("Value", "T", Value(0)), dataIn("Min", "T", Value(0)), dataIn("Max", "T", Value(1)), dataOut("Result", "T")};
        d.run = [](NodeCtx& c) {
            const Value &v = c.in(0), &lo = c.in(1), &hi = c.in(2);
            if (v.isInt() && lo.isInt() && hi.isInt()) c.out(0, Value(std::clamp(v.toInt(), lo.toInt(), hi.toInt())));
            else c.out(0, Value(std::clamp(v.toFloat(), lo.toFloat(), hi.toFloat())));
        };
        r.addNode(std::move(d));
    }

    // comparisons
    auto compare = [&](const char* id, Intrinsic fast, const char* title, const char* kw, bool ordered, auto fn) {
        NodeDef d = pureNode(id, title, "Math|Comparison");
        d.intrinsic = fast;
        d.keywords = kw;
        if (ordered) d.typeParams.push_back({"T", {"int", "float", "string"}, "int"});
        else d.typeParams.push_back({"T", {}, "int"});
        d.pins = {reads(dataIn("A", "T")), reads(dataIn("B", "T")), dataOut("Result", "bool")};
        d.run = [fn](NodeCtx& c) { c.out(0, Value(fn(c.in(0), c.in(1)))); };
        r.addNode(std::move(d));
    };
    ValueLess less;
    compare("cmp.eq", Intrinsic::Eq, "Equal", "==", false, [](const Value& a, const Value& b) { return a == b; });
    compare("cmp.ne", Intrinsic::Ne, "Not Equal", "!=", false, [](const Value& a, const Value& b) { return a != b; });
    compare("cmp.lt", Intrinsic::Lt, "Less", "<", true, [less](const Value& a, const Value& b) { return less(a, b); });
    compare("cmp.le", Intrinsic::Le, "Less Or Equal", "<=", true, [less](const Value& a, const Value& b) { return !less(b, a); });
    compare("cmp.gt", Intrinsic::Gt, "Greater", ">", true, [less](const Value& a, const Value& b) { return less(b, a); });
    compare("cmp.ge", Intrinsic::Ge, "Greater Or Equal", ">=", true, [less](const Value& a, const Value& b) { return !less(a, b); });

    // logic
    auto logic = [&](const char* id, Intrinsic fast, const char* title, const char* kw, auto fn) {
        NodeDef d = pureNode(id, title, "Math|Logic");
        d.intrinsic = fast;
        d.keywords = kw;
        d.pins = {dataIn("A", "bool", Value(false)), dataIn("B", "bool", Value(false)), dataOut("Result", "bool")};
        builtins::variadic(d, "bool", Value(fast == Intrinsic::And));
        d.run = [fn](NodeCtx& c) {
            bool value = c.inBool(0);
            for (size_t i = 1; i < c.inputCount(); ++i) value = fn(value, c.inBool(i));
            c.out(0, Value(value));
        };
        r.addNode(std::move(d));
    };
    logic("logic.and", Intrinsic::And, "And", "&&", [](bool a, bool b) { return a && b; });
    logic("logic.or", Intrinsic::Or, "Or", "||", [](bool a, bool b) { return a || b; });
    logic("logic.xor", Intrinsic::Xor, "Xor", "^", [](bool a, bool b) { return a != b; });
    {
        NodeDef d = pureNode("logic.not", "Not", "Math|Logic");
        d.intrinsic = Intrinsic::Not;
        d.keywords = "!";
        d.pins = {dataIn("Value", "bool", Value(false)), dataOut("Result", "bool")};
        d.run = [](NodeCtx& c) { c.out(0, Value(!c.inBool(0))); };
        r.addNode(std::move(d));
    }

    // float functions via reflection
    r.addFunction("Math.Sin", [](double x) { return std::sin(x); }, {"X"}).makePure();
    r.addFunction("Math.Cos", [](double x) { return std::cos(x); }, {"X"}).makePure();
    r.addFunction("Math.Tan", [](double x) { return std::tan(x); }, {"X"}).makePure();
    r.addFunction("Math.Sqrt", [](double x) { return std::sqrt(x); }, {"X"}).makePure();
    r.addFunction("Math.Floor", [](double x) { return std::floor(x); }, {"X"}).makePure();
    r.addFunction("Math.Ceil", [](double x) { return std::ceil(x); }, {"X"}).makePure();
    r.addFunction("Math.Round", [](double x) { return std::round(x); }, {"X"}).makePure();
    r.addFunction("Math.Pow", [](double b, double e) { return std::pow(b, e); }, {"Base", "Exponent"}).makePure();
    r.addFunction("Math.Asin", [](double x) { return std::asin(x); }, {"X"}).makePure();
    r.addFunction("Math.Acos", [](double x) { return std::acos(x); }, {"X"}).makePure();
    r.addFunction("Math.Atan", [](double x) { return std::atan(x); }, {"X"}).makePure();
    r.addFunction("Math.Atan2", [](double y, double x) { return std::atan2(y, x); }, {"Y", "X"}).makePure().withKeywords("angle");
    r.addFunction("Math.Exp", [](double x) { return std::exp(x); }, {"X"}).makePure();
    r.addFunction("Math.Log", [](double x) { return std::log(x); }, {"X"}).makePure().withKeywords("ln logarithm");
    r.addFunction("Math.Pi", []() { return 3.14159265358979323846; }).makePure().withKeywords("constant").withResultName("Pi");
    r.addFunction("Math.Lerp", [](double a, double b, double t, bool clamp) {
        if (clamp) t = std::clamp(t, 0.0, 1.0);
        return a + (b - a) * t;
    }, {"A", "B", "Alpha", "Clamp Alpha"}).makePure().withDefault(1, Value(1.0));
    // Random nodes are exec nodes: each time one runs it draws ONE number, and every pin connected to it reads that number. (A pure
    // node would draw again for every node that reads it: Print and Set of the same Random node would see different numbers.)
    r.addFunction("Math.Random Float", [](double lo, double hi) {
        if (!std::isfinite(lo) || !std::isfinite(hi)) throw ScriptError("Expected a finite random range.");
        if (hi < lo) std::swap(lo, hi);
        if (lo == hi) return lo;
        const double t = std::uniform_real_distribution<double>(0.0, 1.0)(rng());
        return std::min(std::lerp(lo, hi, t), std::nextafter(hi, lo));
    }, {"Min", "Max"}).withDefault(1, Value(1.0))
        .withKeywords("rand").withDoc("A random number from Min (included) to Max (excluded).");
    r.addFunction("Math.Random Int", [](int64_t lo, int64_t hi) {
        if (hi < lo) std::swap(lo, hi);
        return std::uniform_int_distribution<int64_t>(lo, hi)(rng());
    }, {"Min", "Max"}).withDefault(1, Value(100)).withKeywords("rand").withDoc("A whole number from Min to Max (both included), drawn each time the node runs.");
    r.addFunction("Math.Set Random Seed", [](int64_t seed) { rng().seed(static_cast<uint64_t>(seed)); }, {"Seed"})
        .withKeywords("rand seed repeatable deterministic").withDoc("The Random nodes of this script give the same numbers after the same seed.");
    r.addFunction("Math.Float To Int", [](double x) { return static_cast<int64_t>(x); }, {"Value"}).makePure().withKeywords("truncate");
}

// ------------------------------------------------------------------ containers
// The first data input of an Array / Map node is the container: a node that modifies it changes the one it is connected to (containers
// are references inside a graph), every other node only reads it. Neither copies it.
void markContainerAccess(NodeDef& d, bool mutating) {
    for (auto& p : d.pins)
        if (p.kind == PinKind::Data && p.dir == PinDir::In) {
            p.access = mutating ? PinAccess::Modify : PinAccess::Read;
            return;
        }
}

void registerContainers(Registry& r) {
    auto arrayNode = [&](const char* id, Intrinsic fast, const char* title, bool pure, bool mutates, std::vector<PinDef> pins, std::function<void(NodeCtx&)> run) {
        NodeDef d = pure ? pureNode(id, title, "Containers|Array") : execNode(id, title, "Containers|Array");
        d.intrinsic = fast;
        d.typeParams.push_back({"T", {}, "int"});
        for (auto& p : pins) d.pins.push_back(std::move(p));
        d.mutatesFirstInput = mutates;
        markContainerAccess(d, mutates);
        d.keywords = "array list vector";
        d.run = std::move(run);
        r.addNode(std::move(d));
    };
    arrayNode("array.add", Intrinsic::ArrayAdd, "Add", false, true,
              {dataIn("Array", "array<T>"), dataIn("Item", "T"), advanced(dataIn("Unique", "bool", false)),
               advanced(dataOut("Added", "bool")), advanced(dataOut("Index", "int"))}, [](NodeCtx& c) {
        auto& a = arrayArg(c, 0);
        if (c.inBool(2)) {
            auto found = std::find(a.items.begin(), a.items.end(), c.in(1));
            if (found != a.items.end()) {
                c.out(0, Value(false));
                c.out(1, Value(static_cast<int64_t>(found - a.items.begin())));
                return;
            }
        }
        c.instance().checkContainerSize(a.items.size() + 1);
        a.items.push_back(c.in(1).deepCopy());
        c.out(0, Value(true));
        c.out(1, Value(static_cast<int64_t>(a.items.size() - 1)));
    });
    arrayNode("array.insert", Intrinsic::None, "Insert", false, true,
              {dataIn("Array", "array<T>"), dataIn("Index", "int", Value(0)), dataIn("Item", "T"), advanced(dataIn("Allow Duplicate", "bool", true))}, [](NodeCtx& c) {
        auto& a = arrayArg(c, 0);
        int64_t i = checkIndex(c, c.inInt(1), a.items.size(), true);
        if (!c.inBool(3) && std::find(a.items.begin(), a.items.end(), c.in(2)) != a.items.end()) return;
        c.instance().checkContainerSize(a.items.size() + 1);
        a.items.insert(a.items.begin() + i, c.in(2).deepCopy());
    });
    arrayNode("array.set", Intrinsic::ArraySet, "Set Item", false, true,
              {dataIn("Array", "array<T>"), dataIn("Index", "int", 0), dataIn("Item", "T"),
               advanced(dataIn("Resize If Needed", "bool", false))}, [](NodeCtx& c) {
        auto& a = arrayArg(c, 0);
        const auto index = c.inInt(1);
        if (c.inBool(3) && index >= 0 && static_cast<uint64_t>(index) >= a.items.size()) {
            if (static_cast<uint64_t>(index) >= a.items.max_size()) c.error("Array index is too large.");
            c.instance().checkContainerSize(static_cast<size_t>(index) + 1);
            auto item = c.in(2).deepCopy();
            while (a.items.size() < static_cast<size_t>(index)) a.items.push_back(c.registry().defaultValue(a.elem));
            a.items.push_back(std::move(item));
            return;
        }
        a.items[static_cast<size_t>(checkIndex(c, index, a.items.size()))] = c.in(2).deepCopy();
    });
    arrayNode("array.remove", Intrinsic::None, "Remove At", false, true,
              {dataIn("Array", "array<T>"), dataIn("Index", "int", 0), advanced(dataIn("Count", "int", 1))}, [](NodeCtx& c) {
        auto& a = arrayArg(c, 0);
        const auto count = c.inInt(2);
        const auto index = checkIndex(c, c.inInt(1), a.items.size(), count == 0);
        if (count < 0 || static_cast<uint64_t>(count) > a.items.size() - static_cast<size_t>(index))
            c.error("Removal range is outside the array.");
        a.items.erase(a.items.begin() + index, a.items.begin() + index + count);
    });
    arrayNode("array.clear", Intrinsic::None, "Clear", false, true, {dataIn("Array", "array<T>")}, [](NodeCtx& c) { arrayArg(c, 0).items.clear(); });
    arrayNode("array.get", Intrinsic::ArrayGet, "Get Item", true, false, {dataIn("Array", "array<T>"), dataIn("Index", "int", Value(0)), aliases(dataOut("Item", "T"))}, [](NodeCtx& c) {
        auto& a = arrayArg(c, 0);
        c.out(0, a.items[static_cast<size_t>(checkIndex(c, c.inInt(1), a.items.size()))]);
    });
    arrayNode("array.length", Intrinsic::ArrayLength, "Length", true, false, {dataIn("Array", "array<T>"), dataOut("Length", "int")},
              [](NodeCtx& c) { c.out(0, Value(static_cast<int64_t>(arrayArg(c, 0).items.size()))); });
    arrayNode("array.contains", Intrinsic::None, "Contains", true, false, {dataIn("Array", "array<T>"), reads(dataIn("Item", "T")), dataOut("Contains", "bool")}, [](NodeCtx& c) {
        auto& a = arrayArg(c, 0);
        c.out(0, Value(std::find(a.items.begin(), a.items.end(), c.in(1)) != a.items.end()));
    });
    arrayNode("array.find", Intrinsic::None, "Find", true, false,
              {dataIn("Array", "array<T>"), reads(dataIn("Item", "T")), advanced(dataIn("Start", "int", 0)),
               advanced(dataIn("Direction", "SearchDirection", 0)), dataOut("Index", "int"), advanced(dataOut("Found", "bool"))}, [](NodeCtx& c) {
        const auto& items = arrayArg(c, 0).items;
        const auto begin = items.begin() + std::clamp<int64_t>(c.inInt(2), 0, static_cast<int64_t>(items.size()));
        int64_t index = -1;
        if (c.inInt(3)) {
            const auto end = std::make_reverse_iterator(begin);
            auto found = std::find(items.rbegin(), end, c.in(1));
            if (found != end) index = static_cast<int64_t>(found.base() - items.begin()) - 1;
        } else {
            auto found = std::find(begin, items.end(), c.in(1));
            if (found != items.end()) index = static_cast<int64_t>(found - items.begin());
        }
        c.out(0, Value(index));
        c.out(1, Value(index >= 0));
    });
    arrayNode("array.removeitem", Intrinsic::None, "Remove Item", false, true,
              {dataIn("Array", "array<T>"), reads(dataIn("Item", "T")), advanced(dataIn("Remove All", "bool", false)),
               dataOut("Removed", "bool"), advanced(dataOut("Removed Count", "int"))}, [](NodeCtx& c) {
        auto& a = arrayArg(c, 0);
        const size_t before = a.items.size();
        if (c.inBool(2)) std::erase(a.items, c.in(1));
        else if (auto it = std::find(a.items.begin(), a.items.end(), c.in(1)); it != a.items.end()) a.items.erase(it);
        c.out(0, Value(before != a.items.size()));
        c.out(1, Value(static_cast<int64_t>(before - a.items.size())));
    });
    arrayNode("array.sort", Intrinsic::None, "Sort", false, true,
              {dataIn("Array", "array<T>"), advanced(dataIn("Descending", "bool", false))}, [](NodeCtx& c) {
        auto& a = arrayArg(c, 0);
        if (c.inBool(1)) std::stable_sort(a.items.rbegin(), a.items.rend(), ValueLess());
        else std::stable_sort(a.items.begin(), a.items.end(), ValueLess());
    });
    arrayNode("array.reverse", Intrinsic::None, "Reverse", false, true, {dataIn("Array", "array<T>")},
              [](NodeCtx& c) { auto& a = arrayArg(c, 0); std::reverse(a.items.begin(), a.items.end()); });
    arrayNode("array.slice", Intrinsic::None, "Slice", true, false,
              {dataIn("Array", "array<T>"), dataIn("Start", "int", Value(0)), dataIn("Length", "int", Value(-1)),
               advanced(dataIn("Step", "int", 1)), dataOut("Result", "array<T>")}, [](NodeCtx& c) {
        auto& a = arrayArg(c, 0);
        const size_t size = a.items.size();
        const size_t start = static_cast<size_t>(std::clamp<int64_t>(c.inInt(1), 0, static_cast<int64_t>(size)));
        const int64_t len = c.inInt(2);                 // < 0: up to the end
        const size_t end = len < 0 ? size : start + static_cast<size_t>(std::min<int64_t>(len, static_cast<int64_t>(size - start)));
        auto out = std::make_shared<ArrayData>();
        out->elem = a.elem;
        const int64_t step = c.inInt(3);
        if (!step) c.error("Slice requires a nonzero Step.");
        const auto stride = step < 0 ? uint64_t(0) - static_cast<uint64_t>(step) : static_cast<uint64_t>(step);
        const auto length = end - start;
        out->items.reserve(length ? static_cast<size_t>(1 + (length - 1) / stride) : 0);
        for (uint64_t i = 0; i < length; i += stride)
            out->items.push_back(a.items[step > 0 ? start + i : end - 1 - i].deepCopy());
        c.out(0, Value(std::move(out)));
    });
    arrayNode("array.isempty", Intrinsic::None, "Is Empty", true, false, {dataIn("Array", "array<T>"), dataOut("Empty", "bool")},
              [](NodeCtx& c) { c.out(0, Value(arrayArg(c, 0).items.empty())); });
    {
        NodeDef d = pureNode("array.make", "Make Array", "Containers|Array");
        d.keywords = "array literal";
        d.typeParams.push_back({"T", {}, "int"});
        d.settings = {countOption("count", "Elements", 2, 0, 64)};
        d.dynamicPins = [s = d.settings[0]](const Node& n, const NodeBuildCtx&, std::vector<PinDef>& pins) {
            const int count = countSetting(n, s);
            for (int i = 0; i < count; ++i) pins.push_back(dataIn("[" + std::to_string(i) + "]", "T"));
            pins.push_back(dataOut("Array", "array<T>"));
        };
        d.expand = [pins = d.dynamicPins](const NodeBuildCtx& ctx, std::vector<NodeTemplate>& out) {
            // Existing nodes without a stored count keep their original two elements.
            NodeTemplate entry;
            entry.props["count"] = "1";
            Node probe;
            probe.props = entry.props;
            pins(probe, ctx, entry.pins);
            out.push_back(std::move(entry));
        };
        d.run = [](NodeCtx& c) {
            auto a = std::make_shared<ArrayData>();
            // the element type of the output (array<T>, as the compiler resolved it: also a struct of the script)
            const CompiledNode& n = c.node();
            const TypeDesc* t = n.dataOut.empty() ? nullptr : n.pins[static_cast<size_t>(n.dataOut[0])].type;
            a->elem = t && t->kind == TypeKind::Array ? t->elem : c.registry().tAny();
            for (size_t i = 0; i < c.inputCount(); ++i) a->items.push_back(c.in(i).deepCopy());
            c.out(0, Value(std::move(a)));
        };
        r.addNode(std::move(d));
    }

    auto mapNode = [&](const char* id, Intrinsic fast, const char* title, bool pure, bool mutates, std::vector<PinDef> pins, std::function<void(NodeCtx&)> run,
                       const std::string& keywords = {}, const std::string& doc = {}) {
        NodeDef d = pure ? pureNode(id, title, "Containers|Map") : execNode(id, title, "Containers|Map");
        d.intrinsic = fast;
        d.typeParams.push_back({"K", {}, "string"});
        d.typeParams.push_back({"V", {}, "int"});
        for (auto& p : pins) d.pins.push_back(std::move(p));
        d.mutatesFirstInput = mutates;
        markContainerAccess(d, mutates);
        d.keywords = "map dictionary table" + (keywords.empty() ? std::string() : " " + keywords);
        d.doc = doc;
        d.run = std::move(run);
        r.addNode(std::move(d));
    };
    enum class EntryMode { AddOrUpdate, AddOnly, UpdateOnly };
    r.registerEnum<EntryMode>("EntryMode").value("Add or Update", EntryMode::AddOrUpdate)
        .value("Add Only", EntryMode::AddOnly).value("Update Only", EntryMode::UpdateOnly);
    mapNode("map.set", Intrinsic::MapSet, "Set Entry", false, true,
            {dataIn("Map", "map<K,V>"), dataIn("Key", "K"), dataIn("Value", "V"), advanced(dataIn("Mode", "EntryMode", 0)),
             advanced(dataOut("Inserted", "bool")), advanced(dataOut("Success", "bool"))}, [](NodeCtx& c) {
        auto& m = mapArg(c, 0);
        auto it = m.items.find(c.in(1));
        const bool insert = it == m.items.end();
        const auto mode = static_cast<EntryMode>(c.inInt(3));
        const bool allowed = insert ? mode != EntryMode::UpdateOnly : mode != EntryMode::AddOnly;
        if (allowed) {
            if (insert) {
                c.instance().checkContainerSize(m.items.size() + 1);
                m.items.emplace(c.in(1), c.in(2).deepCopy());
            } else it->second = c.in(2).deepCopy();
        }
        c.out(0, Value(allowed && insert));
        c.out(1, Value(allowed));
    }, "add set entry insert put update", "Adds the entry; when the map has the key already, its value is changed.");
    mapNode("map.remove", Intrinsic::None, "Remove Entry", false, true,
            {dataIn("Map", "map<K,V>"), dataIn("Key", "K"), advanced(dataOut("Removed", "bool"))},
            [](NodeCtx& c) { c.out(0, Value(mapArg(c, 0).items.erase(c.in(1)) != 0)); });
    mapNode("map.clear", Intrinsic::None, "Clear", false, true, {dataIn("Map", "map<K,V>")}, [](NodeCtx& c) { mapArg(c, 0).items.clear(); });
    mapNode("map.get", Intrinsic::MapGet, "Get Item", true, false, {dataIn("Map", "map<K,V>"), reads(dataIn("Key", "K")), aliases(dataOut("Value", "V")), dataOut("Found", "bool")}, [](NodeCtx& c) {
        auto& m = mapArg(c, 0);
        auto it = m.items.find(c.in(1));
        c.out(0, it == m.items.end() ? c.registry().defaultValue(m.val) : it->second);
        c.out(1, Value(it != m.items.end()));
    }, "get entry find lookup value", "The value of the key; when the map does not have it, Found is off and Value is the default of the type.");
    mapNode("map.contains", Intrinsic::MapContains, "Contains Key", true, false, {dataIn("Map", "map<K,V>"), reads(dataIn("Key", "K")), dataOut("Contains", "bool")},
            [](NodeCtx& c) { c.out(0, Value(mapArg(c, 0).items.count(c.in(1)) > 0)); });
    mapNode("map.length", Intrinsic::MapLength, "Length", true, false, {dataIn("Map", "map<K,V>"), dataOut("Length", "int")},
            [](NodeCtx& c) { c.out(0, Value(static_cast<int64_t>(mapArg(c, 0).items.size()))); });
    mapNode("map.keys", Intrinsic::None, "Keys", true, false, {dataIn("Map", "map<K,V>"), advanced(dataIn("Descending", "bool", false)), dataOut("Keys", "array<K>")}, [](NodeCtx& c) {
        auto& m = mapArg(c, 0);
        auto a = std::make_shared<ArrayData>();
        a->elem = m.key;
        for (auto& [k, v] : m.items) a->items.push_back(k);
        if (c.inBool(1)) std::reverse(a->items.begin(), a->items.end());
        c.out(0, Value(std::move(a)));
    });
    mapNode("map.values", Intrinsic::None, "Values", true, false, {dataIn("Map", "map<K,V>"), advanced(dataIn("Descending", "bool", false)), dataOut("Values", "array<V>")}, [](NodeCtx& c) {
        auto& m = mapArg(c, 0);
        auto a = std::make_shared<ArrayData>();
        a->elem = m.val;
        for (auto& [k, v] : m.items) a->items.push_back(v);
        if (c.inBool(1)) std::reverse(a->items.begin(), a->items.end());
        c.out(0, Value(std::move(a)));
    });
}

} // namespace

void registerStrings(Registry& reg);       // BuiltinsString.cpp
void registerTimeNodes(Registry& reg);     // BuiltinsTime.cpp
void registerBytesNodes(Registry& reg);    // BuiltinsBytes.cpp
void registerGraphicsTypes(Registry& reg);  // Drawing.cpp
void registerStructNodes(Registry& reg);   // BuiltinsStructs.cpp

void registerBuiltins(Registry& reg) {
    reg.beginSource("core");
    registerScriptNodes(reg);
    registerFlow(reg);
    registerMath(reg);
    registerStrings(reg);
    registerContainers(reg);
    registerTimeNodes(reg);
    registerBytesNodes(reg);
    registerGraphicsTypes(reg);
    registerStructNodes(reg);
    for (const auto* id : {"flow.foreach", "flow.foreachmap"})
        advancedInputs(reg, id, {"Descending"});
    for (const auto* id : {"flow.doonce", "flow.gate"})
        advancedInputs(reg, id, {"Start Closed"});
    advancedOutputs(reg, "flow.flipflop", {"Is A"});
    for (const auto* id : {"fn:Bytes.Slice", "array.slice", "fn:String.Substring", "fn:String.Remove"})
        advancedInputs(reg, id, {"Length"});
    advancedInputs(reg, "fn:Bytes.Find", {"Start"});
    advancedInputs(reg, "fn:Bytes.To Hex", {"Spaced"});
    advancedInputs(reg, "fn:Graphics.Make Font", {"Font File", "Face", "Strikeout"});
    advancedInputs(reg, "fn:Graphics.Make Color", {"Alpha"});
    advancedInputs(reg, "fn:Graphics.Make Color HSV", {"Alpha"});
    advancedInputs(reg, "time.make", {"Millisecond", "Local"});
    advancedInputs(reg, "time.break", {"Local"});
    advancedOutputs(reg, "time.break", {"Millisecond", "Weekday", "Day Of Year"});
    advancedInputs(reg, "time.parse", {"Local"});
    advancedInputs(reg, "fn:Time.Format Date Time", {"Local"});
    for (const char* name : {"Contains", "Split", "Starts With", "Ends With", "Compare", "Find Last",
                             "Find All", "Count Occurrences", "Remove Prefix", "Remove Suffix"})
        advancedInputs(reg, std::string("fn:String.") + name, {"Ignore Case"});
    advancedInputs(reg, "string.foreachchar", {"Start", "Count", "Descending"});
    advancedInputs(reg, "string.splitonce", {"Ignore Case", "Direction"});
    advancedInputs(reg, "fn:String.Split", {"Trim Items", "Remove Empty", "Max Splits"});
    advancedInputs(reg, "fn:String.Split Lines", {"Trim Items", "Remove Empty"});
    advancedInputs(reg, "string.diff", {"Ignore Case", "Trim Lines", "Inline"});
    advancedOutputs(reg, "string.diff", {"Left Index", "Right Index", "Row", "First Block", "Row Changed"});
    advancedInputs(reg, "fn:String.Join", {"Skip Empty", "Prefix", "Suffix"});
    advancedInputs(reg, "fn:String.Find All", {"Start", "Limit", "Allow Overlap"});
    advancedInputs(reg, "fn:String.Count Occurrences", {"Allow Overlap"});
    advancedInputs(reg, "fn:String.Format Int", {"Uppercase", "Minimum Digits"});
    advancedInputs(reg, "fn:String.Format Float", {"Trim Trailing Zeros", "Scientific"});
    advancedInputs(reg, "fn:String.Replace", {"Ignore Case", "Limit"});
    advancedInputs(reg, "fn:String.Find", {"Start", "Ignore Case", "Direction"});
    advancedInputs(reg, "fn:String.Trim Whitespace", {"Side"});
    advancedInputs(reg, "fn:String.Pad Left", {"Side"});
    advancedInputs(reg, "fn:Math.Random Float", {"Min", "Max"});
    advancedInputs(reg, "fn:Math.Lerp", {"Clamp Alpha"});
    advancedInputs(reg, "fn:String.Pad Left", {"Character"});
    advancedInputs(reg, "fn:String.Pad Right", {"Character"});
    advancedInputs(reg, "fn:String.Format Int", {"Base"});
    reg.endSource();
}

} // namespace fg
