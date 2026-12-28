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

if(NOT CMAKE_CROSSCOMPILING)
    set(package_signal ${CMAKE_COMMAND} "-DCHECKER=$<TARGET_FILE:fgext-check>" "-DPLUGINS=$<TARGET_FILE_DIR:Signal>"
        "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/package/$<CONFIG>" -P "${CMAKE_CURRENT_SOURCE_DIR}/Package.cmake")
    add_custom_target(SignalPackage COMMAND ${package_signal} DEPENDS fgext-check Signal SignalUI VERBATIM)
    add_test(NAME SignalExtensionPackage COMMAND ${package_signal})
    set_tests_properties(SignalExtensionPackage PROPERTIES FIXTURES_SETUP signal_extension)
    add_test(NAME SignalExtensionScript COMMAND flow "${CMAKE_CURRENT_BINARY_DIR}/package/$<CONFIG>/Level.flow")
    add_test(NAME SignalExtensionForm COMMAND flowgui --check "${CMAKE_CURRENT_SOURCE_DIR}/Panel.flowui")
    set_tests_properties(SignalExtensionScript SignalExtensionForm PROPERTIES
        FIXTURES_REQUIRED signal_extension ENVIRONMENT "FLOW_EXTENSION_PATH=${CMAKE_CURRENT_BINARY_DIR}/package/$<CONFIG>/Signal")
    set_tests_properties(SignalExtensionScript PROPERTIES PASS_REGULAR_EXPRESSION "100")
endif()
