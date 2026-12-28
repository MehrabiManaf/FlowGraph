# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.24)
string(RANDOM LENGTH 16 nonce)
set(scratch "${CMAKE_CURRENT_BINARY_DIR}/store-test-${nonce}")
if(EXISTS "${scratch}")
    message(FATAL_ERROR "Test directory already exists")
endif()
file(MAKE_DIRECTORY "${scratch}")
set(ENV{FLOW_EXTENSION_HOME} "${scratch}/home")
unset(ENV{FLOW_EXTENSION_PATH})

# A new optional release can depend on the renderer bundled with the application.
file(COPY "${PACKAGE}/Signal" DESTINATION "${scratch}")
file(READ "${scratch}/Signal/extension.json" manifest)
string(JSON manifest SET "${manifest}" version "\"1.1.0\"")
# Exercise an update without an optional icon.
string(JSON manifest REMOVE "${manifest}" icon)
string(JSON manifest SET "${manifest}" dependencies [=[ [{"id":"flowgraph.graphics","version":"^1.0.0"}] ]=])
file(WRITE "${scratch}/Signal/extension.json" "${manifest}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${scratch}/update.fgext" --format=zip --
    extension.json runtime controls WORKING_DIRECTORY "${scratch}/Signal" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${TEST}" "${PACKAGE}" "${scratch}/update.fgext"
    WORKING_DIRECTORY "${scratch}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${FLOW}" "${PACKAGE}/Level.flow" OUTPUT_VARIABLE result
    OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
if(NOT result STREQUAL "100")
    message(FATAL_ERROR "Unexpected output from the installed provider")
endif()
execute_process(COMMAND "${GUI}" --check "${PANEL}" COMMAND_ERROR_IS_FATAL ANY)
file(REMOVE_RECURSE "${scratch}")
