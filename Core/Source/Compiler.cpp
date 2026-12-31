// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <FlowGraph/Compiler.hpp>
#include <FlowGraph/Compatibility.hpp>
#include "InputSource.hpp"

#include <algorithm>
#include <functional>
#include <set>
#include <string_view>

namespace fg {

namespace {

using Severity = Diagnostic::Severity;

// The default of a variable or an unconnected input: the value the script gives, converted to the type, or the type's default when
// there is none or it does not fit - also a number that is not one of the enum's values (a value of the type the variable had
// before, an enum value that was removed): it would show as a bare number in the editor.
Value defaultFor(const Registry& reg, const Value& given, const TypeDesc* t) {
    try {
        if (given.isNull()) return reg.defaultValue(t);
        Value v = reg.convert(given, t);
        if (t && t->isEnum() && !t->enumValues.empty() && !t->hasEnumValue(v.toInt())) return reg.defaultValue(t);
        return v;
    } catch (const ScriptError&) {
        return reg.defaultValue(t);
    }
}

std::string fallbackOf(const TypeParam& tp) {
    if (!tp.allowed.empty() && std::find(tp.allowed.begin(), tp.allowed.end(), tp.fallback) == tp.allowed.end()) return tp.allowed.front();
    return tp.fallback;
}

// Everything the compiler knows about one node while it is being analysed.
struct Work {
    const Node* node = nullptr;
    const NodeDef* def = nullptr;
    std::map<std::string, std::string> args;   // resolved type parameters
    std::set<std::string> inferred;            // the ones that were not given by the user
    std::vector<PinDef> raw;
    std::vector<TypeExpr> exprs;
    std::vector<CompiledPin> pins;
};

bool accessesObject(const PinDef& pin, const TypeDesc* type) {
    return (pin.access == PinAccess::Read || pin.access == PinAccess::Modify) && type && type->isClass();
}

void resolvePins(const TypeScope& types, Work& w) {
    const Registry& reg = types.registry();
    w.pins.clear();
    w.exprs.clear();
    if (!w.def) return;
    int ord[2][2] = {{0, 0}, {0, 0}};
    for (auto& pd : w.raw) {
        CompiledPin cp;
        cp.name = pd.name;
        cp.kind = pd.kind;
        cp.dir = pd.dir;
        cp.byRef = pd.byRef;
        cp.isConst = pd.isConst;
        cp.hidden = pd.hidden;
        cp.advanced = pd.advanced;
        cp.doc = pd.doc;
        cp.ordinal = ord[static_cast<int>(pd.kind)][static_cast<int>(pd.dir)]++;
        if (pd.kind == PinKind::Exec) {
            w.exprs.emplace_back();
            w.pins.push_back(std::move(cp));
            continue;
        }
        TypeExpr e = TypeExpr::parse(pd.type);
        std::map<std::string, std::string> eff = w.args;
        for (auto& tp : w.def->typeParams) {
            if (e.mentions(tp.name) && !w.args.count(tp.name)) {
                cp.wildcard = true;
                eff[tp.name] = fallbackOf(tp);
            }
        }
        cp.type = types.resolveType(e.substitute(eff));
        if (!cp.type) cp.type = reg.tAny();
        if (pd.access != PinAccess::Value && (cp.type->isContainer() || cp.type->isStruct() || cp.type->isClass() ||
                                              (pd.access == PinAccess::Alias && cp.type->kind == TypeKind::Any))) {
            cp.byRef = true;
            if (pd.access == PinAccess::Read) cp.isConst = true;
        }
        if (cp.dir == PinDir::In) {
            Value d = pd.def;
            auto it = w.node->defaults.find(pd.name);
            if (it != w.node->defaults.end()) d = it->second;
            cp.def = defaultFor(reg, d, cp.type);
        }
        w.exprs.push_back(std::move(e));
        w.pins.push_back(std::move(cp));
    }
}

int pinIndex(const std::vector<CompiledPin>& pins, const std::string& name, PinDir dir) {
    for (size_t i = 0; i < pins.size(); ++i)
        if (pins[i].dir == dir && pins[i].name == name) return static_cast<int>(i);
    return -1;
}

// Binds type parameters mentioned by `pat` using the concrete type `actual`. Returns true on change.
enum class Binding { Infer, Promote, Container };

bool unify(Work& w, const TypeExpr& pat, const TypeDesc* actual, Binding binding) {
    if (!actual || actual->kind == TypeKind::Void || (actual->kind == TypeKind::Any && binding != Binding::Container)) return false;
    if (pat.isPlain()) {
        const TypeParam* tp = w.def->typeParam(pat.name);
        if (!tp) return false;
        if (!tp->allowed.empty() && std::find(tp->allowed.begin(), tp->allowed.end(), actual->name) == tp->allowed.end()) return false;
        auto it = w.args.find(pat.name);
        // The connected container owns its element types, including a literal 'any'.
        // A later item link must not specialize it and turn a write into a write to a copy.
        if (binding == Binding::Container && !w.node->typeArgs.contains(pat.name)) {
            w.inferred.erase(pat.name);
            if (it != w.args.end() && it->second == actual->name) return false;
            w.args[pat.name] = actual->name;
            return true;
        }
        if (it == w.args.end()) {
            w.args[pat.name] = actual->name;
            w.inferred.insert(pat.name);
            return true;
        }
        if (binding == Binding::Promote && w.inferred.count(pat.name) && it->second == "int" && actual->kind == TypeKind::Float &&
            (tp->allowed.empty() || std::find(tp->allowed.begin(), tp->allowed.end(), "float") != tp->allowed.end())) {
            it->second = "float";
            return true;
        }
        return false;
    }
    bool changed = false;
    const auto nested = binding == Binding::Container ? binding : Binding::Infer;
    if (pat.isArray() && actual->kind == TypeKind::Array) changed |= unify(w, pat.args[0], actual->elem, nested);
    else if (pat.isMap() && actual->kind == TypeKind::Map) {
        changed |= unify(w, pat.args[0], actual->keyType, nested);
        changed |= unify(w, pat.args[1], actual->elem, nested);
    }
    return changed;
}

bool mentionsParams(const Work& w, const TypeExpr& e) {
    for (auto& tp : w.def->typeParams)
        if (e.mentions(tp.name)) return true;
    return false;
}

struct GraphCompiler {
    const Script& script;
    const Registry& reg;
    Program& prog;
    const CompileOptions& options;
    const TypeScope& types;

    void diag(Severity s, const std::string& graph, NodeId node, const std::string& msg) {
        Diagnostic d;
        d.severity = s;
        d.graph = graph;
        d.node = node;
        d.message = msg;
        if (s == Severity::Error) prog.hasErrors = true;
        prog.diagnostics.push_back(std::move(d));
    }

    const TypeDesc* typeFor(const std::string& expr, const std::string& graph, NodeId node, const std::string& what) {
        const TypeDesc* t = types.findType(expr);
        if (!t) {
            diag(Severity::Error, graph, node, "Unknown type '" + expr + "' for " + what);
            return reg.tAny();
        }
        return t;
    }

    Value convertDefault(const Value& def, const TypeDesc* t) { return defaultFor(reg, def, t); }

    // ------------------------------------------------------------------ pass A: structure
    void declare() {
        prog.registry = &reg;
        prog.name = script.name;
        std::set<std::string> seen;
        for (auto& v : script.variables) {
            CompiledVariable cv;
            cv.decl = v;
            cv.type = typeFor(v.type, "", 0, "variable '" + v.name + "'");
            cv.def = convertDefault(v.def, cv.type);
            if (!seen.insert(v.name).second) diag(Severity::Error, "", 0, "Duplicate variable '" + v.name + "'");
            prog.variables.push_back(std::move(cv));
        }
        std::set<std::string> graphNames;
        for (auto& g : script.graphs) {
            if (!graphNames.insert(g.name).second) diag(Severity::Error, g.name, 0, "Duplicate graph name '" + g.name + "'");
            CompiledGraph cg;
            cg.name = g.name;
            cg.kind = g.kind;
            for (auto& p : g.inputs) {
                cg.inputs.push_back({p, typeFor(p.type, g.name, 0, "parameter '" + p.name + "'")});
                if (p.byRef) cg.hasRefParams = true;
            }
            for (auto& p : g.outputs) cg.outputs.push_back({p, typeFor(p.type, g.name, 0, "output '" + p.name + "'")});
            for (auto& v : g.locals) {
                CompiledVariable cv;
                cv.decl = v;
                cv.type = typeFor(v.type, g.name, 0, "local variable '" + v.name + "'");
                cv.def = convertDefault(v.def, cv.type);
                cg.locals.push_back(std::move(cv));
            }
            if (g.kind == GraphKind::Function) prog.functions[g.name] = static_cast<int>(prog.graphs.size());
            prog.graphs.push_back(std::move(cg));
        }
    }

    // ------------------------------------------------------------------ pass B: one graph
    void compileGraph(size_t gi) {
        const Graph& g = script.graphs[gi];
        CompiledGraph& cg = prog.graphs[gi];
        NodeBuildCtx bctx{reg, &script, &g, &types};
        constexpr std::string_view hostVariablePrefix = Registry::hostVariablePrefix;

        std::vector<Work> work(g.nodes.size());
        for (size_t i = 0; i < g.nodes.size(); ++i) {
            const Node& n = g.nodes[i];
            Work& w = work[i];
            w.node = &n;
            w.def = reg.findNode(n.def);
            w.args = n.typeArgs;
            if (!w.def) {
                if (n.def.rfind("event:", 0) == 0) diag(Severity::Error, g.name, n.id, "This application does not provide the event '" + n.def.substr(6) + "'");
                else if (n.def.starts_with(hostVariablePrefix))
                    diag(Severity::Error, g.name, n.id, "Host reference '" + n.def.substr(hostVariablePrefix.size()) + "' is unavailable");
                else diag(Severity::Error, g.name, n.id, "Unknown node type '" + n.def + "' (missing plugin?)");
            } else {
                if (const auto& deprecated = w.def->deprecation; deprecated) {
                    auto message = "'" + w.def->title + "' is deprecated since " + deprecated.since + ".";
                    if (!deprecated.replacement.empty()) message += " " + deprecated.replacement;
                    diag(Severity::Warning, g.name, n.id, message);
                }
                w.raw = collectPinDefs(n, *w.def, reg, &script, &g, &types);
                if (w.def->eventGraphOnly && g.kind != GraphKind::Event)
                    diag(Severity::Error, g.name, n.id, "'" + w.def->title + "' can only be used in an event graph");
                if (w.def->functionGraphOnly && g.kind != GraphKind::Function)
                    diag(Severity::Error, g.name, n.id, "'" + w.def->title + "' can only be used in a function graph");
                if (options.allowNode && !options.allowNode(*w.def))
                    diag(Severity::Error, g.name, n.id, "'" + w.def->title + "' is not allowed in this application");
            }
            resolvePins(types, w);
            cg.nodeIndex[n.id] = static_cast<int>(i);
        }
        (void)bctx;

        // ---- locate pins of every connection (skipping broken ones)
        struct Link { int from, fpin, to, tpin; };
        std::vector<Link> links;
        for (auto& c : g.connections) {
            auto fi = cg.nodeIndex.find(c.fromNode);
            auto ti = cg.nodeIndex.find(c.toNode);
            if (fi == cg.nodeIndex.end() || ti == cg.nodeIndex.end()) {
                diag(Severity::Error, g.name, fi == cg.nodeIndex.end() ? c.toNode : c.fromNode, "Connection refers to a node that does not exist");
                continue;
            }
            Work& fw = work[static_cast<size_t>(fi->second)];
            Work& tw = work[static_cast<size_t>(ti->second)];
            if (!fw.def && tw.def && fw.node->def.starts_with(hostVariablePrefix)) {
                const int input = pinIndex(tw.pins, c.toPin, PinDir::In);
                if (input < 0 || !accessesObject(tw.raw[static_cast<size_t>(input)], tw.pins[static_cast<size_t>(input)].type))
                    diag(Severity::Error, g.name, c.toNode, "Input '" + c.toPin + "' refers to unavailable host reference '" +
                         fw.node->def.substr(hostVariablePrefix.size()) + "'");
            }
            if (!fw.def || !tw.def) continue;
            int fp = pinIndex(fw.pins, c.fromPin, PinDir::Out);
            int tp = pinIndex(tw.pins, c.toPin, PinDir::In);
            if (fp < 0) { diag(Severity::Error, g.name, c.fromNode, "Missing output pin '" + c.fromPin + "'"); continue; }
            if (tp < 0) { diag(Severity::Error, g.name, c.toNode, "Missing input pin '" + c.toPin + "'"); continue; }
            if (fw.pins[static_cast<size_t>(fp)].kind != tw.pins[static_cast<size_t>(tp)].kind) {
                diag(Severity::Error, g.name, c.toNode, "Cannot connect an execution pin to a data pin ('" + c.fromPin + "' -> '" + c.toPin + "')");
                continue;
            }
            links.push_back({fi->second, fp, ti->second, tp});
        }

        // Infer across automatic reroutes as if the pins were connected directly. Otherwise a
        // consumer (e.g. Print String) can set the type of a shared wire before its producer does.
        // A disconnected or explicitly typed reroute is itself a source. Keep the original links
        // for diagnostics, including cycles, and for the editor.
        std::vector<const Link*> producer(work.size());
        for (const auto& l : links) {
            const auto& target = work[l.to];
            if (target.def->op == NodeOp::Reroute && !target.node->typeArgs.contains("T"))
                producer[l.to] = &l;
        }
        std::vector<char> visited(work.size());
        std::vector<int> path;
        for (size_t i = 0; i < producer.size(); ++i) {
            if (!producer[i] || visited[i]) continue;
            path.clear();
            int at = static_cast<int>(i);
            while (producer[at] && !visited[at]) {
                visited[at] = true;
                path.push_back(at);
                at = producer[at]->from;
            }
            const auto* root = producer[at] ? producer[at] : producer[path.back()];
            for (int index : path) producer[index] = root;
        }

        // ---- infer type parameters from connections
        for (int pass = 0; pass < 16; ++pass) {
            std::set<int> dirty;
            for (auto l : links) {
                if (producer[l.to]) continue;
                if (const auto* root = producer[l.from]) {
                    l.from = root->from;
                    l.fpin = root->fpin;
                }
                Work& fw = work[static_cast<size_t>(l.from)];
                Work& tw = work[static_cast<size_t>(l.to)];
                const CompiledPin& fp = fw.pins[static_cast<size_t>(l.fpin)];
                const CompiledPin& tp = tw.pins[static_cast<size_t>(l.tpin)];
                if (fp.kind != PinKind::Data) continue;
                const TypeExpr& fe = fw.exprs[static_cast<size_t>(l.fpin)];
                const TypeExpr& te = tw.exprs[static_cast<size_t>(l.tpin)];
                if (!fp.wildcard && tw.def && mentionsParams(tw, te)) {
                    const bool container = fp.type->isContainer() && (tw.def->op == NodeOp::Reroute ||
                        ((te.isArray() || te.isMap()) && tw.raw[static_cast<size_t>(l.tpin)].access != PinAccess::Value));
                    if (unify(tw, te, fp.type, container ? Binding::Container : Binding::Promote)) dirty.insert(l.to);
                }
                if (!tp.wildcard && fw.def && mentionsParams(fw, fe) && unify(fw, fe, tp.type, Binding::Infer)) dirty.insert(l.from);
            }
            if (dirty.empty()) break;
            for (int i : dirty) resolvePins(types, work[static_cast<size_t>(i)]);
        }
        for (size_t i = 0; i < producer.size(); ++i) {
            const auto* root = producer[i];
            if (!root || producer[root->from]) continue; // cyclic wires are diagnosed below
            const auto& pin = work[root->from].pins[root->fpin];
            work[i].args["T"] = pin.type->name;
            resolvePins(types, work[i]);
            if (pin.wildcard) for (auto& p : work[i].pins) p.wildcard = true;
        }

        // ---- build compiled nodes
        int slot = 0;
        cg.nodes.resize(g.nodes.size());
        for (size_t i = 0; i < g.nodes.size(); ++i) {
            const Node& n = g.nodes[i];
            Work& w = work[i];
            CompiledNode& cn = cg.nodes[i];
            cn.id = n.id;
            cn.index = static_cast<int>(i);
            cn.defId = n.def;
            cn.def = w.def;
            cn.x = n.x;
            cn.y = n.y;
            cn.comment = n.comment;
            cn.props = n.props;
            cn.typeArgs = w.args;
            cn.title = nodeTitle(n, w.def);
            if (w.def && w.def->op == NodeOp::FunctionEntry) cn.title = g.name;       // the entry node is named after its function
            if (w.def) {
                cn.op = w.def->op;
                cn.fast = cn.op == NodeOp::GetVariable ? Intrinsic::GetVar : w.def->intrinsic;
                cn.pure = w.def->pure;
                for (auto& tp : w.def->typeParams) {
                    auto it = w.args.find(tp.name);
                    if (it == w.args.end() || tp.allowed.empty()) continue;
                    if (std::find(tp.allowed.begin(), tp.allowed.end(), it->second) == tp.allowed.end())
                        diag(Severity::Error, g.name, n.id, "'" + w.def->title + "' does not support the type '" + it->second + "'");
                }
            }
            cn.pins = std::move(w.pins);
            for (size_t p = 0; p < cn.pins.size(); ++p) {
                const CompiledPin& cp = cn.pins[p];
                auto& list = cp.kind == PinKind::Exec ? (cp.dir == PinDir::In ? cn.execIn : cn.execOut)
                                                       : (cp.dir == PinDir::In ? cn.dataIn : cn.dataOut);
                list.push_back(static_cast<int>(p));
            }
            if (!cn.props.empty()) {
                for (const auto& pin : cn.pins) {
                    if (!pin.hidden || !canSplitPin(pin.type) || !cn.props.contains(splitProperty(pin.dir, pin.name))) continue;
                    const auto& list = pin.dir == PinDir::In ? cn.dataIn : cn.dataOut;
                    int first = -1;
                    const auto count = int(pin.type->isStruct() ? pin.type->fields.size() : pin.type->properties.size());
                    const auto& field = pin.type->isStruct() ? pin.type->fields.front().name : pin.type->properties.front().name;
                    for (int j = int(list.size()) - count; j >= 0; --j)
                        if (cn.pins[list[j]].name == pin.name + "." + field) { first = j; break; }
                    if (first < 0) continue;
                    cn.splits.push_back({pin.dir, pin.ordinal, first, count});
                    cn.fast = Intrinsic::None;
                }
            }
            cn.inputs.assign(cn.dataIn.size(), DataSource{});
            cn.execTarget.assign(cn.execOut.size(), -1);
            cn.execTargetPin.assign(cn.execOut.size(), -1);
            // Alias analysis needs a distinct index for every output, including editor-only wires.
            cn.outBase = slot;
            slot += static_cast<int>(cn.dataOut.size());
        }
        cg.slotCount = slot;

        // ---- wire
        for (auto& l : links) {
            CompiledNode& from = cg.nodes[static_cast<size_t>(l.from)];
            CompiledNode& to = cg.nodes[static_cast<size_t>(l.to)];
            CompiledPin& fp = from.pins[static_cast<size_t>(l.fpin)];
            CompiledPin& tp = to.pins[static_cast<size_t>(l.tpin)];
            if ((fp.hidden && from.props.contains(splitProperty(fp.dir, fp.name))) ||
                (tp.hidden && to.props.contains(splitProperty(tp.dir, tp.name)))) {
                diag(Severity::Error, g.name, to.id, "Recombine a split pin before connecting its parent.");
                continue;
            }
            if (fp.kind == PinKind::Exec) {
                int& target = from.execTarget[static_cast<size_t>(fp.ordinal)];
                if (target >= 0) diag(Severity::Warning, g.name, from.id, "Execution output '" + fp.name + "' is connected more than once; only the last link is used");
                target = l.to;
                from.execTargetPin[static_cast<size_t>(fp.ordinal)] = l.tpin;
                fp.connected = tp.connected = true;
                continue;
            }
            if (!reg.canConnect(fp.type, tp.type)) {
                diag(Severity::Error, g.name, to.id, "Cannot connect '" + fp.type->name + "' to '" + tp.type->name + "' (" + from.title + "." + fp.name + " -> " + to.title + "." + tp.name + ")");
                continue;
            }
            DataSource& ds = to.inputs[static_cast<size_t>(tp.ordinal)];
            if (tp.connected) diag(Severity::Warning, g.name, to.id, "Input '" + tp.name + "' is connected more than once; only the last link is used");
            ds.node = l.from;
            ds.pin = l.fpin;
            ds.pure = from.pure;
            if (from.op == NodeOp::FunctionEntry) {
                ds.kind = DataSource::Kind::Param;
                ds.slot = fp.ordinal;
            } else {
                ds.kind = DataSource::Kind::Slot;
            }
            ds.from = fp.type;
            ds.to = tp.type;
            ds.convert = fp.type != tp.type && tp.type->kind != TypeKind::Any;
            fp.connected = tp.connected = true;
        }

        resolveReferences(gi);
        const auto reroutes = validate(gi, work);

        // Only materialized outputs need a frame slot. Validation has already seen the original wires.
        for (auto& cn : cg.nodes) {
            if (cn.op == NodeOp::Reroute) {
                cn.outBase = -1;
                continue;
            }
            cn.outBase = static_cast<int>(cg.slotTypes.size());
            for (int p : cn.dataOut) {
                const auto* type = cn.pins[p].type;
                cg.slotTypes.push_back(type);
                cg.slotInit.push_back(type ? reg.defaultValue(type) : Value());
            }
        }
        cg.slotCount = static_cast<int>(cg.slotTypes.size());

        // The pure-cycle check visits producers before consumers. Flatten each wire once, even for
        // long chains with fan-out. Keep the immediate link for editor cycle checks and typed casts.
        auto prepare = [&](CompiledNode& cn) {
            for (size_t i = 0; i < cn.inputs.size(); ++i) {
                auto& ds = cn.inputs[i];
                if (ds.kind == DataSource::Kind::Default) {
                    ds.constant = cn.pins[cn.dataIn[i]].def;
                } else if (ds.kind == DataSource::Kind::Slot) {
                    const auto& src = cg.nodes[ds.node];
                    if (src.op != NodeOp::Reroute) {
                        ds.slot = sourceSlot(cg, ds);
                        continue;
                    }
                    const auto& origin = src.inputs.front();
                    ds.via = ds.node;
                    ds.kind = origin.kind;
                    ds.node = origin.node;
                    ds.pin = origin.pin;
                    ds.slot = origin.slot;
                    ds.pure = origin.pure;
                    ds.convert = ds.convert || origin.convert;
                    if (origin.kind == DataSource::Kind::Default) ds.constant = origin.constant;
                }
            }
        };
        for (int index : reroutes) prepare(cg.nodes[index]);
        for (auto& cn : cg.nodes)
            if (cn.op != NodeOp::Reroute) prepare(cn);

        // Inline instructions implement the original signatures. Decide once,
        // after wiring, whether the node needs its extended implementation.
        for (auto& cn : cg.nodes) {
            if (cn.fast == Intrinsic::None) continue;
            const auto changed = [&](size_t i, int64_t normal) {
                if (i >= cn.dataIn.size()) return false;
                const auto& pin = cn.pins[cn.dataIn[i]];
                return pin.connected || pin.def.toInt() != normal;
            };
            bool extended = false;
            switch (cn.fast) {
            case Intrinsic::Add: case Intrinsic::Mul: case Intrinsic::Min: case Intrinsic::Max:
            case Intrinsic::And: case Intrinsic::Or: case Intrinsic::Xor: extended = cn.dataIn.size() > 2; break;
            case Intrinsic::For: extended = changed(2, 1) || changed(3, 0); break;
            case Intrinsic::ForEach: extended = changed(2, 0) || changed(3, -1); break;
            case Intrinsic::ArrayAdd: extended = changed(2, 0); break;
            case Intrinsic::ArraySet: case Intrinsic::MapSet: extended = changed(3, 0); break;
            default: break;
            }
            if (extended) cn.fast = Intrinsic::None;
        }

        // ---- how the interpreter reads every input
        for (auto& cn : cg.nodes) {
            for (size_t i = 0; i < cn.inputs.size(); ++i) {
                DataSource& ds = cn.inputs[i];
                if (ds.convert) continue;
                if (ds.kind == DataSource::Kind::Default) {
                    if (!ds.constant.isContainer()) ds.mode = DataSource::Mode::Const;
                } else {
                    ds.mode = ds.kind == DataSource::Kind::Param ? DataSource::Mode::Param
                              : ds.pure                          ? DataSource::Mode::PureSlot
                                                                 : DataSource::Mode::Slot;
                    if (ds.kind == DataSource::Kind::Slot) {
                        const CompiledNode& src = cg.nodes[static_cast<size_t>(ds.node)];
                        if (src.op == NodeOp::GetVariable && src.def && src.resolved >= 0) {
                            ds.varIndex = src.resolved;
                            ds.mode = src.scope == VarScope::Global  ? DataSource::Mode::VarGlobal
                                      : src.scope == VarScope::Local ? DataSource::Mode::VarLocal
                                                                     : DataSource::Mode::VarParam;
                        }
                    }
                }
            }
        }

    }

    // ------------------------------------------------------------------ references
    void resolveReferences(size_t gi) {
        const Graph& g = script.graphs[gi];
        CompiledGraph& cg = prog.graphs[gi];
        bool haveEntry = false;
        for (auto& cn : cg.nodes) {
            if (!cn.def) continue;
            if (cn.defId.rfind("struct.", 0) == 0) {          // the nodes of a struct: the struct (and the field) must be declared
                const StructDecl* s = script.findStruct(cn.prop("struct"));
                if (!s) diag(Severity::Error, g.name, cn.id, "Unknown struct '" + cn.prop("struct") + "'");
                else if (cn.defId == "struct.set" && !s->findField(cn.prop("field")))
                    diag(Severity::Error, g.name, cn.id, "The struct '" + s->name + "' has no field '" + cn.prop("field") + "'");
            }
            switch (cn.op) {
            case NodeOp::FunctionEntry:
                if (g.kind == GraphKind::Function) {
                    if (haveEntry) diag(Severity::Error, g.name, cn.id, "A function graph can only have one entry node");
                    haveEntry = true;
                    cg.entry = cn.index;
                }
                break;
            case NodeOp::Event: {
                // events are provided by the application (event:Name); a script only handles them
                std::string name = cn.defId.rfind("event:", 0) == 0 ? cn.defId.substr(6) : std::string();
                if (name.empty()) {
                    diag(Severity::Error, g.name, cn.id, "Event has no name");
                    break;
                }
                std::string why;
                if (const EventDesc* ev = reg.findEvent(name))
                    if (!hostEventSignatureMatches(*script.findGraph(g.name)->findNode(cn.id), *ev, reg, &why))
                        diag(Severity::Error, g.name, cn.id, "The event '" + name + "' changed: " + why);
                if (prog.events.count(name)) diag(Severity::Error, g.name, cn.id, "Event '" + name + "' is already handled elsewhere");
                else prog.events[name] = {static_cast<int>(gi), cn.index};
                break;
            }
            case NodeOp::GetVariable:
            case NodeOp::SetVariable: {
                std::string name = cn.prop("name");
                std::string scope = cn.prop("scope");
                int idx = -1;
                auto tryLocal = [&] {
                    for (size_t i = 0; i < g.locals.size(); ++i)
                        if (g.locals[i].name == name) { idx = static_cast<int>(i); cn.scope = VarScope::Local; return true; }
                    return false;
                };
                auto tryParam = [&] {
                    for (size_t i = 0; i < g.inputs.size(); ++i)
                        if (g.inputs[i].name == name) { idx = static_cast<int>(i); cn.scope = VarScope::Param; return true; }
                    return false;
                };
                auto tryGlobal = [&] {
                    int i = script.variableIndex(name);
                    if (i >= 0) { idx = i; cn.scope = VarScope::Global; return true; }
                    return false;
                };
                if (scope == "local") tryLocal();
                else if (scope == "param") tryParam();
                else if (scope == "global") tryGlobal();
                else if (!tryLocal() && !tryParam()) tryGlobal();
                if (idx < 0) diag(Severity::Error, g.name, cn.id, "Unknown variable '" + name + "'");
                cn.resolved = idx;
                if (cn.op == NodeOp::SetVariable && cn.scope == VarScope::Param && idx >= 0 && g.inputs[static_cast<size_t>(idx)].isConst)
                    diag(Severity::Error, g.name, cn.id, "Cannot modify the const parameter '" + name + "'");
                break;
            }
            case NodeOp::CallFunction: {
                int fi = prog.graphIndex(cn.prop("function"));
                if (fi < 0 || prog.graphs[static_cast<size_t>(fi)].kind != GraphKind::Function)
                    diag(Severity::Error, g.name, cn.id, "Unknown function '" + cn.prop("function") + "'");
                cn.resolved = fi;
                break;
            }
            default: break;
            }
        }
        if (g.kind == GraphKind::Function && !haveEntry) diag(Severity::Error, g.name, 0, "Function graph has no entry node");
        // An exec node whose results are used but that is never executed: its outputs keep their default values.
        for (auto& cn : cg.nodes) {
            if (!cn.def || cn.pure || cn.execIn.empty()) continue;
            bool execConnected = false, outputUsed = false;
            for (auto& p : cn.pins) {
                if (!p.connected) continue;
                if (p.kind == PinKind::Exec && p.dir == PinDir::In) execConnected = true;
                if (p.kind == PinKind::Data && p.dir == PinDir::Out) outputUsed = true;
            }
            if (outputUsed && !execConnected)
                diag(Severity::Warning, g.name, cn.id, "'" + cn.title + "' is not connected to the execution flow: its outputs keep their default values");
        }
    }

    static int sourceSlot(const CompiledGraph& graph, const DataSource& input) {
        const auto& source = graph.nodes[static_cast<size_t>(input.node)];
        return source.outBase + source.pins[static_cast<size_t>(input.pin)].ordinal;
    }

    // Resolve modifiers once for both diagnostics and the editors. A read-only
    // input describes what this node does, not whether the original is const.
    static std::vector<std::string> resolveAliases(CompiledGraph& cg, const std::vector<Work>& work) {
        struct Edge { int slot; CompiledPin* through; };
        std::vector<std::vector<Edge>> aliases(cg.slotCount);
        std::vector<CompiledPin*> outputs(cg.slotCount);
        std::vector<std::string> origins(cg.slotCount);
        std::vector<int> pending;
        for (auto& node : cg.nodes) {
            const auto& raw = work[node.index].raw;
            for (int index : node.dataOut) {
                auto& pin = node.pins[index];
                const int slot = node.outBase + pin.ordinal;
                outputs[slot] = &pin;
                const bool through = node.def->aliasesFirstInput && pin.ordinal == 0;
                if (through && !node.inputs.empty()) {
                    auto& in = node.pins[node.dataIn.front()];
                    in.byRef = pin.byRef = false;
                    in.isConst = pin.isConst = false;
                    const auto& source = node.inputs.front();
                    if (source.node >= 0 && !source.convert)
                        aliases[sourceSlot(cg, source)].push_back({slot, &in});
                } else if (pin.byRef && raw[index].access == PinAccess::Alias) {
                    // Select can return either branch. Other built-in aliases
                    // expose part of the first input (never an index or key).
                    for (size_t i = 0; i < node.inputs.size(); ++i) {
                        const auto& source = node.inputs[i];
                        if (source.node < 0 || (node.defId == "flow.select" ? i == 0 : i != 0)) continue;
                        aliases[sourceSlot(cg, source)].push_back({slot, nullptr});
                    }
                }
                if (pin.isConst) origins[slot] = node.op == NodeOp::GetVariable ? node.prop("name") : pin.name;
                if (pin.byRef || pin.isConst) pending.push_back(slot);
            }
        }
        // Each flag changes at most once. Long chains and even invalid cycles
        // are bounded without recursion or a depth cutoff.
        while (!pending.empty()) {
            const int slot = pending.back();
            pending.pop_back();
            const auto& src = *outputs[slot];
            for (const auto& edge : aliases[slot]) {
                auto& dst = *outputs[edge.slot];
                if (edge.through && src.byRef && !dst.byRef) {
                    edge.through->byRef = dst.byRef = true;
                    pending.push_back(edge.slot);
                }
                if (src.isConst && !dst.isConst) {
                    dst.isConst = true;
                    if (edge.through) edge.through->isConst = true;
                    origins[edge.slot] = origins[slot];
                    pending.push_back(edge.slot);
                }
            }
        }
        return origins;
    }

    std::vector<int> validate(size_t gi, const std::vector<Work>& work) {
        const Graph& g = script.graphs[gi];
        CompiledGraph& cg = prog.graphs[gi];
        const auto constOrigins = resolveAliases(cg, work);
        auto isConstParam = [&](const CompiledNode& v) {
            return v.op == NodeOp::GetVariable && v.scope == VarScope::Param && v.resolved >= 0 && g.inputs[static_cast<size_t>(v.resolved)].isConst;
        };
        for (auto& cn : cg.nodes) {
            if (!cn.def) continue;
            const auto& declarations = work[static_cast<size_t>(cn.index)].raw;
            for (const int input : cn.dataIn) {
                const size_t index = static_cast<size_t>(input);
                const auto& pin = cn.pins[index];
                if (!pin.connected && accessesObject(declarations[index], pin.type))
                    diag(Severity::Error, g.name, cn.id, "Input '" + pin.name + "' requires a connected object reference");
                if (!pin.connected || !(declarations[index].access == PinAccess::Modify ||
                                        (pin.ordinal == 0 && cn.def->mutatesFirstInput))) continue;
                const auto& source = cn.inputs[pin.ordinal];
                const auto& param = constOrigins[sourceSlot(cg, source)];
                if (!param.empty()) diag(Severity::Error, g.name, cn.id, "'" + cn.title + "' modifies the const parameter '" + param + "'");
                if (source.convert && source.from->isContainer() && pin.type->isContainer())
                    diag(Severity::Error, g.name, cn.id, "Cannot modify '" + source.from->name + "' through a conversion to '" + pin.type->name + "'");
            }
            // by-reference arguments must be variables
            if (cn.op == NodeOp::CallFunction && cn.resolved >= 0) {
                for (size_t i = 0; i < cn.dataIn.size(); ++i) {
                    const CompiledPin& p = cn.pins[static_cast<size_t>(cn.dataIn[i])];
                    if (!p.byRef) continue;
                    const auto* origin = detail::traceInputSource(cg, cn, i);
                    const auto* src = origin ? &cg.nodes[static_cast<size_t>(origin->node)] : nullptr;
                    bool isVar = src && src->op == NodeOp::GetVariable;
                    if (!isVar && !p.isConst) {
                        diag(Severity::Error, g.name, cn.id, "Argument for the by-reference parameter '" + p.name + "' must be a variable");
                    } else if (isVar && !p.isConst && isConstParam(*src)) {
                        diag(Severity::Error, g.name, cn.id, "Cannot pass the const parameter '" + src->prop("name") + "' to the non-const reference '" + p.name + "'");
                    }
                }
            }
            // Explicit writable native references alias a variable or parameter cell, with no conversion.
            if (cn.op == NodeOp::Native) {
                for (const auto& declared : cn.def->pins) {
                    if (!declared.byRef || declared.isConst || declared.dir != PinDir::In || declared.kind != PinKind::Data) continue;
                    const auto* pin = cn.findPin(declared.name, PinDir::In, PinKind::Data);
                    if (!pin) continue;
                    if (!detail::writableInputSource(cg, cn, *pin))
                        diag(Severity::Error, g.name, cn.id, "'" + pin->name + "' requires a writable variable or parameter of the same type");
                }
            }
        }
        // Cycles through pure nodes can never be evaluated. Collect reroutes in dependency order.
        std::vector<int> reroutes;
        enum { White, Gray, Black };
        std::vector<int> color(cg.nodes.size(), White);
        // iterative: a script may chain any number of pure nodes, and recursing along the chain would overflow the stack
        auto visit = [&](int root) {
            std::vector<std::pair<int, size_t>> stack{{root, 0}};      // node, next input to look at
            color[static_cast<size_t>(root)] = Gray;
            while (!stack.empty()) {
                auto& [ni, next] = stack.back();
                const auto& inputs = cg.nodes[static_cast<size_t>(ni)].inputs;
                if (next == inputs.size()) {
                    if (cg.nodes[ni].op == NodeOp::Reroute) reroutes.push_back(ni);
                    color[static_cast<size_t>(ni)] = Black;
                    stack.pop_back();
                    continue;
                }
                const DataSource& ds = inputs[next++];
                if (ds.kind == DataSource::Kind::Default || !ds.pure) continue;
                int c = color[static_cast<size_t>(ds.node)];
                if (c == Gray) return true;
                if (c == White) {
                    color[static_cast<size_t>(ds.node)] = Gray;
                    stack.emplace_back(ds.node, 0);
                }
            }
            return false;
        };
        for (auto& cn : cg.nodes) {
            if (color[static_cast<size_t>(cn.index)] != White) continue;
            if (visit(cn.index)) {
                diag(Severity::Error, g.name, cn.id, "Data connections form a cycle");
                break;
            }
        }
        // execution loops with no way out: plain exec nodes have one way on, so following it from every node finds each loop once
        // (a walk stops at a node an earlier walk has seen; arriving at a node of the current walk is a loop)
        std::vector<int> walk(cg.nodes.size(), 0);
        int walkId = 0;
        for (auto& start : cg.nodes) {
            if (walk[static_cast<size_t>(start.index)] || !isPlainExecNode(start)) continue;
            ++walkId;
            int cur = start.index;
            while (cur >= 0 && !walk[static_cast<size_t>(cur)] && isPlainExecNode(cg.nodes[static_cast<size_t>(cur)])) {
                walk[static_cast<size_t>(cur)] = walkId;
                const CompiledNode& n = cg.nodes[static_cast<size_t>(cur)];
                cur = n.execTarget.empty() ? -1 : n.execTarget[0];
            }
            if (cur >= 0 && walk[static_cast<size_t>(cur)] == walkId)
                diag(Severity::Warning, g.name, cg.nodes[static_cast<size_t>(cur)].id,
                     "These nodes form an execution loop with no way out (no Branch, Delay or other flow node in it): it runs until the "
                     "step limit stops the script");
        }
        return reroutes;
    }
};

} // namespace

// ---------------------------------------------------------------------------- public API
bool isPlainExecNode(const CompiledNode& n) {
    if (!n.def || n.pure) return false;
    if (n.op != NodeOp::Native && n.op != NodeOp::SetVariable) return false;     // calls (may Exit), events, returns...
    if (n.def->style == NodeStyle::Flow || n.def->waits) return false;          // Branch, Delay, loops, Gate, Sequence...
    return !n.execIn.empty() && n.execOut.size() == 1;
}

bool closesEndlessExecLoop(const CompiledGraph& g, int fromIndex, int toIndex) {
    const int count = static_cast<int>(g.nodes.size());
    if (fromIndex < 0 || toIndex < 0 || fromIndex >= count || toIndex >= count) return false;
    if (!isPlainExecNode(g.nodes[static_cast<size_t>(fromIndex)])) return false;
    // plain nodes have one way on: follow it from `toIndex`; arriving at `fromIndex` closes the loop
    int cur = toIndex;
    for (int steps = 0; steps <= count && cur >= 0; ++steps) {
        if (cur == fromIndex) return true;
        const CompiledNode& n = g.nodes[static_cast<size_t>(cur)];
        if (!isPlainExecNode(n)) return false;
        cur = n.execTarget.empty() ? -1 : n.execTarget[0];
    }
    return false;
}

bool closesPureDataCycle(const CompiledGraph& g, int fromIndex, int toIndex) {
    const int count = static_cast<int>(g.nodes.size());
    if (fromIndex < 0 || toIndex < 0 || fromIndex >= count || toIndex >= count) return false;
    if (!g.nodes[static_cast<size_t>(fromIndex)].pure) return false;
    // what `fromIndex` is computed from, through pure nodes: if `toIndex` is among it, the new link makes it depend on itself
    std::vector<char> seen(g.nodes.size(), 0);
    std::vector<int> todo{fromIndex};
    while (!todo.empty()) {
        const int i = todo.back();
        todo.pop_back();
        if (seen[static_cast<size_t>(i)]) continue;
        seen[static_cast<size_t>(i)] = 1;
        for (const DataSource& ds : g.nodes[static_cast<size_t>(i)].inputs) {
            const int dependency = ds.via >= 0 ? ds.via : ds.node;
            if (dependency < 0 || !g.nodes[dependency].pure) continue;
            if (dependency == toIndex) return true;
            todo.push_back(dependency);
        }
    }
    return false;
}

std::string nodeTitle(const Node& n, const NodeDef* def) {
    if (def) {
        if (def->op == NodeOp::CallFunction) return n.prop("function").empty() ? def->title : n.prop("function");
        if (def->op == NodeOp::GetVariable) return "Get " + n.prop("name");
        if (def->op == NodeOp::SetVariable) return "Set " + n.prop("name");
        // an enum literal shows its value ("Weekday.Friday"), a Switch on Enum its enum ("Switch on Weekday"), as in the palette
        if (def->id.rfind("enum:", 0) == 0) {
            std::string v = n.prop("value");
            if (v.empty() && !def->settings.empty()) v = def->settings.front().def;
            return v.empty() ? def->title : def->title + "." + v;
        }
        if (def->id == "flow.switch.enum" && !n.prop("enum").empty()) return "Switch on " + n.prop("enum");
        // the nodes of a struct of the script: "Make Point", "Break Point", "Set Point.X"
        if (!n.prop("struct").empty()) {
            if (def->id == "struct.make") return "Make " + n.prop("struct");
            if (def->id == "struct.break") return "Break " + n.prop("struct");
            if (def->id == "struct.set") return "Set " + n.prop("struct") + "." + n.prop("field");
        }
        return def->title;
    }
    return n.def;
}

std::vector<PinDef> collectPinDefs(const Node& node, const NodeDef& def, const Registry& reg, const Script* script, const Graph* graph,
                                   const TypeScope* types) {
    std::vector<PinDef> pins = def.pins;
    if (def.dynamicPins) {
        NodeBuildCtx ctx{reg, script, graph, types};
        def.dynamicPins(node, ctx, pins);
    }
    if (def.customInputs)
        for (auto& p : node.inputs) pins.push_back(dataIn(p.name, p.type, p.def));
    if (def.customOutputs)
        for (auto& p : node.outputs) pins.push_back(dataOut(p.name, p.type));
    // Keep the original ordinals intact. Only the visible component pins are
    // additional inputs/outputs and each is a normal, typed connection.
    if (!node.props.empty() && (def.op == NodeOp::Native || def.op == NodeOp::Event) && !def.dynamicPins) {
        const auto original = pins.size();
        for (std::size_t i = 0; i < original; ++i) {
            auto parent = pins[i];
            if (parent.kind != PinKind::Data || parent.hidden || parent.byRef || parent.access != PinAccess::Value ||
                !node.props.contains(splitProperty(parent.dir, parent.name))) continue;
            const auto* t = types ? types->findType(parent.type) : reg.findType(parent.type);
            if (!canSplitPin(t)) continue;
            pins[i].hidden = true;
            const auto it = node.defaults.find(parent.name);
            auto values = pinFields(reg, t, defaultFor(reg, it == node.defaults.end() ? parent.def : it->second, t));
            for (std::size_t f = 0; f < values.size(); ++f) {
                const auto& name = t->isStruct() ? t->fields[f].name : t->properties[f].name;
                const auto* field = t->isStruct() ? t->fields[f].type : t->properties[f].type;
                const auto key = parent.name + "." + name;
                pins.push_back(parent.dir == PinDir::In ? dataIn(key, field->name, values[f]) : dataOut(key, field->name));
            }
        }
    }
    return pins;
}

std::vector<CompiledPin> buildNodePins(const Node& node, const Registry& reg, const Script* script, const Graph* graph,
                                       const TypeScope* types) {
    Work w;
    w.node = &node;
    w.def = reg.findNode(node.def);
    if (!w.def) return {};
    std::shared_ptr<TypeScope> own;                 // the types of the script, when the caller has none at hand
    if (!types) {
        own = script ? TypeScope::forScript(reg, *script) : std::make_shared<TypeScope>(reg);
        types = own.get();
    }
    w.args = node.typeArgs;
    w.raw = collectPinDefs(node, *w.def, reg, script, graph, types);
    resolvePins(*types, w);
    return std::move(w.pins);
}

std::shared_ptr<Program> compile(const Script& script, const Registry& reg, const CompileOptions& options) {
    auto prog = std::make_shared<Program>();
    std::vector<std::string> structErrors;
    auto types = TypeScope::forScript(reg, script, &structErrors);
    prog->types = types;
    GraphCompiler gc{script, reg, *prog, options, *types};
    for (auto& e : structErrors) gc.diag(Severity::Error, "", 0, e);
    gc.declare();
    for (size_t i = 0; i < script.graphs.size(); ++i) gc.compileGraph(i);
    return prog;
}

} // namespace fg
