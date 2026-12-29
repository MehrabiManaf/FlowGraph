// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraph/Program.hpp>

namespace fg::detail {

// Follow reroutes and nodes whose output aliases their first input, keeping the originating pin.
inline const DataSource* traceInputSource(const CompiledGraph& graph, const CompiledNode& node, size_t ordinal) {
    const CompiledNode* current = &node;
    for (size_t guard = 0; guard < graph.nodes.size(); ++guard) {
        if (ordinal >= current->inputs.size()) return nullptr;
        const auto& input = current->inputs[ordinal];
        if (input.kind == DataSource::Kind::Default) return nullptr;
        const auto& source = graph.nodes[static_cast<size_t>(input.node)];
        if (source.op != NodeOp::Reroute && !(source.def && source.def->aliasesFirstInput)) return &input;
        current = &source;
        ordinal = 0;
    }
    return nullptr;
}

inline const DataSource* writableInputSource(const CompiledGraph& graph, const CompiledNode& node, const CompiledPin& pin) {
    const auto* input = traceInputSource(graph, node, static_cast<size_t>(pin.ordinal));
    if (!input) return nullptr;
    const auto& source = graph.nodes[static_cast<size_t>(input->node)];
    const auto& output = source.pins[static_cast<size_t>(input->pin)];
    if (output.isConst || output.type != pin.type) return nullptr;
    if (input->kind == DataSource::Kind::Param) return input;
    if (source.op != NodeOp::GetVariable || source.resolved < 0) return nullptr;
    if (source.scope == VarScope::Param && graph.inputs[static_cast<size_t>(source.resolved)].decl.isConst) return nullptr;
    return input;
}

} // namespace fg::detail
