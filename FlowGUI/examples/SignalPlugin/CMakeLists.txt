# SPDX-License-Identifier: MIT
# Keep test/example plugins out of the installed plugin search path.
set(signal_plugins "${CMAKE_CURRENT_BINARY_DIR}/plugins/$<CONFIG>")
foreach(module Signal SignalUI)
    set(folder "${signal_plugins}")
    if(module STREQUAL "SignalUI")
        string(APPEND folder "/Signal.controls")
    endif()
    add_library(${module} MODULE ${module}.cpp)
    target_link_libraries(${module} PRIVATE FlowGraph::Core ${CMAKE_DL_LIBS})
    set_target_properties(${module} PROPERTIES PREFIX "" SUFFIX "${CMAKE_SHARED_LIBRARY_SUFFIX}"
        RUNTIME_OUTPUT_DIRECTORY "${folder}" LIBRARY_OUTPUT_DIRECTORY "${folder}")
endforeach()
file(GENERATE OUTPUT "${signal_plugins}/Signal.controls/Meter.flowui"
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/Meter.flowui")
