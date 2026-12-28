# SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
# SPDX-License-Identifier: MIT
add_executable(flow main.cpp)
target_link_libraries(flow PRIVATE FlowGraphCore FlowGraph::Extensions)
target_include_directories(flow PRIVATE ${PROJECT_SOURCE_DIR}/Core/Source)
if(MINGW)
    target_link_options(flow PRIVATE -municode)
endif()
target_compile_definitions(flow PRIVATE FG_VERSION="${PROJECT_VERSION}")     # flow --version

# Docs/NodeReference.md: the reference of everything a script of the standard applications can use (built in, without plugins).
# Not part of the normal build: `cmake --build <dir> --target node_reference` after nodes were added or changed.
add_custom_target(node_reference
    COMMAND flow --no-plugins --reference ${CMAKE_SOURCE_DIR}/Docs/NodeReference.md
    DEPENDS flow
    COMMENT "Writing Docs/NodeReference.md"
    VERBATIM)
