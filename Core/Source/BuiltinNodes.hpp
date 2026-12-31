// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraph/Registry.hpp>
#include <FlowGraph/Script.hpp>

#include <charconv>

namespace fg::builtins {
// "operands" is also the editor's contract for adding the next input on the node.
// Keep A and B stable so existing links, defaults and two-input fast paths survive.
inline void variadic(NodeDef& d, std::string type, Value initial = {}) {
    NodeSetting count;
    count.key = "operands";
    count.label = "Inputs";
    count.min = 2;
    count.max = 26;
    count.def = "2";
    d.settings.push_back(count);
    d.dynamicPins = [type = std::move(type), initial, count](const Node& n, const NodeBuildCtx&, std::vector<PinDef>& pins) {
        const auto text = n.prop(count.key);
        int size = 2;
        auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), size);
        if (ec != std::errc() || end != text.data() + text.size() || size < count.min || size > count.max) return;
        for (int i = 2; i < size; ++i)
            pins.insert(pins.begin() + i, dataIn(std::string(1, char('A' + i)), type, initial));
    };
}

void configureConcat(NodeDef& d);

inline NodeDef flowNode(std::string id, std::string title, std::string category) {
    NodeDef d;
    d.id = std::move(id);
    d.title = std::move(title);
    d.category = std::move(category);
    d.style = NodeStyle::Flow;
    return d;
}

inline NodeDef pureNode(std::string id, std::string title, std::string category) {
    NodeDef d;
    d.id = std::move(id);
    d.title = std::move(title);
    d.category = std::move(category);
    d.pure = true;
    d.style = NodeStyle::Pure;
    return d;
}

} // namespace fg::builtins
