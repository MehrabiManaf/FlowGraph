# SPDX-License-Identifier: MIT
# Stage the declared modules, icon and sample form from a native build.
cmake_minimum_required(VERSION 3.21)
execute_process(COMMAND "${CHECKER}" --host OUTPUT_VARIABLE host OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
string(REPLACE "\n" "\n  " host "${host}")
string(JSON platform GET "${host}" platform)
string(JSON architecture GET "${host}" architecture)
if(platform STREQUAL "windows")
    set(suffix .dll)
elseif(platform STREQUAL "macos")
    set(suffix .dylib)
else()
    set(suffix .so)
endif()

set(stage "${OUT}/Signal")
file(MAKE_DIRECTORY "${stage}/runtime" "${stage}/controls")
file(COPY_FILE "${CMAKE_CURRENT_LIST_DIR}/icon.svg" "${stage}/icon.svg")
file(COPY_FILE "${PLUGINS}/Signal${suffix}" "${stage}/runtime/Signal${suffix}")
file(COPY_FILE "${PLUGINS}/Signal.controls/SignalUI${suffix}" "${stage}/controls/SignalUI${suffix}")
file(COPY_FILE "${PLUGINS}/Signal.controls/Meter.flowui" "${stage}/controls/Meter.flowui")
configure_file("${CMAKE_CURRENT_LIST_DIR}/extension.json.in" "${stage}/extension.json" @ONLY)
execute_process(COMMAND "${CHECKER}" "${stage}" COMMAND_ERROR_IS_FATAL ANY)
set(archive "${OUT}/Signal-1.0.0-${platform}-${architecture}.fgext")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${archive}" --format=zip --
                extension.json icon.svg "runtime/Signal${suffix}" "controls/SignalUI${suffix}" controls/Meter.flowui
                WORKING_DIRECTORY "${stage}" COMMAND_ERROR_IS_FATAL ANY)
message(STATUS "Created ${archive}")

# Exercise the packaged provider without changing the legacy plugin example.
file(READ "${CMAKE_CURRENT_LIST_DIR}/Level.flow" script)
string(JSON script SET "${script}" version 3)
string(JSON script SET "${script}" extensions [=[ [{"id":"flowgraph.signal","version":"^1.0.0","resolved":"1.0.0"}] ]=])
file(WRITE "${OUT}/Level.flow" "${script}\n")
