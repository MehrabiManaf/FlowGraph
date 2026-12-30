// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraph/Registry.hpp>

#include <algorithm>
#include <initializer_list>
#include <string_view>

namespace fg {
// Apply after registering the functions, without changing the plugin parameter ABI.
inline void advancedInputs(Registry& reg, const std::string& id, std::initializer_list<std::string_view> names) {
    if (auto* node = reg.mutableNode(id))
        for (auto& pin : node->pins)
            if (pin.kind == PinKind::Data && pin.dir == PinDir::In &&
                std::find(names.begin(), names.end(), pin.name) != names.end())
                pin.advanced = true;
}
} // namespace fg
