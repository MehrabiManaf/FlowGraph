// SPDX-License-Identifier: MIT
#include <FlowGraph/Plugin.hpp>
#include <stdexcept>

static void registerMeter(fg::Registry& reg) {
    if (!reg.findNode("fn:Signal.Level") || !reg.findNode("m:FormLabel.Set Text"))
        throw std::runtime_error("SignalUI requires Signal and FlowGUI.");
    reg.addFunction("Signal.Meter Text", [](int level) { return std::to_string(level) + "%"; }, {"Level"})
        .makePure().withResultName("Text");
}

FG_PLUGIN(reg) { registerMeter(reg); }
