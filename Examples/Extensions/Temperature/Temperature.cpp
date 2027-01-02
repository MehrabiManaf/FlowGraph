// SPDX-License-Identifier: MIT
#include <FlowGraph/Plugin.hpp>

#ifdef TEMPERATURE_SHARED_HELPER
double fahrenheit(double celsius);
#else
static double fahrenheit(double celsius) { return celsius * 1.8 + 32.0; }
#endif

FG_PLUGIN(reg) {
    reg.addFunction("Temperature.To Fahrenheit", &fahrenheit, {"Celsius"})
        .makePure().withResultName("Fahrenheit");
}
