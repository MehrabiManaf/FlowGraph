// SPDX-License-Identifier: MIT
#include <FlowGraph/Plugin.hpp>

FG_PLUGIN(reg) {
    reg.addFunction("Temperature.To Fahrenheit", [](double celsius) { return celsius * 1.8 + 32.0; }, {"Celsius"})
        .makePure().withResultName("Fahrenheit");
}
