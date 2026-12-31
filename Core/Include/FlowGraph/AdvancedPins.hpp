// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraph/Registry.hpp>

#include <algorithm>
#include <initializer_list>
#include <string_view>

namespace fg {
// Optional presentation only. The compiler and the VM keep the complete signature.
inline PinDef advanced(PinDef pin) {
    pin.advanced = true;
    return pin;
}

// For reflected functions and methods, call after registering the signature.
inline void advancedPins(Registry& reg, const std::string& id, PinDir dir, std::initializer_list<std::string_view> names) {
    if (auto* node = reg.mutableNode(id)) {
        for (auto& pin : node->pins)
            if (pin.kind == PinKind::Data && pin.dir == dir && std::find(names.begin(), names.end(), pin.name) != names.end())
                pin.advanced = true;
    }
}
inline void advancedInputs(Registry& reg, const std::string& id, std::initializer_list<std::string_view> names) {
    advancedPins(reg, id, PinDir::In, names);
}
inline void advancedOutputs(Registry& reg, const std::string& id, std::initializer_list<std::string_view> names) {
    advancedPins(reg, id, PinDir::Out, names);
}
} // namespace fg
