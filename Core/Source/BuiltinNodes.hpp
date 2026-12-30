// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraph/Registry.hpp>

namespace fg::builtins {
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
