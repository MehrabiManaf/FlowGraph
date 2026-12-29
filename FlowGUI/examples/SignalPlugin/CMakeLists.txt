# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.21)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(Signal VERSION 1.0.0 LANGUAGES CXX)
    find_package(FlowGraph REQUIRED COMPONENTS ExtensionSDK)
endif()

# Keep test/example plugins out of the installed plugin search path.
set(signal_plugins "${CMAKE_CURRENT_BINARY_DIR}/plugins/$<CONFIG>")
foreach(module Signal SignalUI)
    set(folder "${signal_plugins}")
    if(module STREQUAL "SignalUI")
        string(APPEND folder "/Signal.controls")
    endif()
    flowgraph_add_plugin(${module} ${module}.cpp)
    set_target_properties(${module} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${folder}" LIBRARY_OUTPUT_DIRECTORY "${folder}")
endforeach()
file(GENERATE OUTPUT "${signal_plugins}/Signal.controls/Meter.flowui"
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/Meter.flowui")

if(NOT CMAKE_CROSSCOMPILING)
    flowgraph_package_extension(SignalPackage MANIFEST extension.json.in
        RUNTIME Signal GUI SignalUI FILES icon.svg CONTROLS Meter.flowui TEST SignalExtensionPackage)

    # Keep the source example usable with the legacy plugin path too.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Level.flow")
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/Level.flow" script)
    string(JSON script SET "${script}" version 3)
    string(JSON script SET "${script}" extensions [=[ [{"id":"flowgraph.signal","version":"^1.0.0","resolved":"1.0.0"}] ]=])
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/package/$<CONFIG>/Level.flow" CONTENT "${script}\n")
endif()
if(TARGET SignalPackage AND TARGET flow AND TARGET flowgui)
    set_tests_properties(SignalExtensionPackage PROPERTIES FIXTURES_SETUP signal_extension)
    add_test(NAME SignalExtensionScript COMMAND flow "${CMAKE_CURRENT_BINARY_DIR}/package/$<CONFIG>/Level.flow")
    add_test(NAME SignalExtensionForm COMMAND flowgui --check "${CMAKE_CURRENT_SOURCE_DIR}/Panel.flowui")
    set_tests_properties(SignalExtensionScript SignalExtensionForm PROPERTIES
        FIXTURES_REQUIRED signal_extension ENVIRONMENT "FLOW_EXTENSION_PATH=${CMAKE_CURRENT_BINARY_DIR}/package/$<CONFIG>/Signal")
    set_tests_properties(SignalExtensionScript PROPERTIES PASS_REGULAR_EXPRESSION "100")
endif()
