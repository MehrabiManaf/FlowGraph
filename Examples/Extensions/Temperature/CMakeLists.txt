# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.21)
project(Temperature LANGUAGES CXX)
find_package(FlowGraph REQUIRED COMPONENTS ExtensionSDK)

flowgraph_add_plugin(Temperature Temperature.cpp)
option(TEMPERATURE_SHARED_HELPER "Demonstrate packaging a private native dependency" OFF)
if(TEMPERATURE_SHARED_HELPER)
    add_library(TemperatureMath SHARED TemperatureMath.cpp)
    set_target_properties(TemperatureMath PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
    target_compile_definitions(Temperature PRIVATE TEMPERATURE_SHARED_HELPER)
    target_link_libraries(Temperature PRIVATE TemperatureMath)
    set(helper RUNTIME_FILES "$<TARGET_FILE:TemperatureMath>")
endif()

flowgraph_package_extension(TemperaturePackage
    RUNTIME Temperature MANIFEST extension.json.in
    FILES examples/Convert.flow
    ${helper})
