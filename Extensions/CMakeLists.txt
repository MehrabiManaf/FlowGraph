# SPDX-License-Identifier: MIT
add_library(FlowGraphExtensions STATIC Source/Manifest.cpp Source/Version.cpp Source/Project.cpp Source/Packages.cpp Source/Store.cpp Source/Bundles.cpp)
add_library(FlowGraph::Extensions ALIAS FlowGraphExtensions)
target_include_directories(FlowGraphExtensions PUBLIC Include PRIVATE "${PROJECT_SOURCE_DIR}/Core/Source")
target_link_libraries(FlowGraphExtensions PUBLIC FlowGraph::Core)
target_compile_definitions(FlowGraphExtensions PRIVATE FG_VERSION="${PROJECT_VERSION}")

# Developer tool only. Neither the library nor the checker ships in the base applications.
add_executable(fgext-check EXCLUDE_FROM_ALL Check.cpp)
add_executable(FlowGraph::fgext-check ALIAS fgext-check)
target_link_libraries(fgext-check PRIVATE FlowGraph::Extensions)
