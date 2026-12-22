// SPDX-License-Identifier: MIT
#include <FlowGraph/Plugin.hpp>
#include <algorithm>

FG_PLUGIN(reg) {
    reg.addFunction("Signal.Level", [](int sample) { return std::clamp(sample, 0, 100); }, {"Sample"})
        .makePure().withResultName("Level");
}
