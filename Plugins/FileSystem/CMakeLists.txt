# SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
# SPDX-License-Identifier: MIT
add_library(FileSystem MODULE FileSystem.cpp)
target_link_libraries(FileSystem PRIVATE FlowGraphCore ${CMAKE_DL_LIBS})
fg_bundle(FileSystem flowgraph.filesystem 1.0.0 "Read and write files, work with folders and paths, and inspect file metadata.")
if(TARGET FlowGraphTests)
    add_dependencies(FlowGraphTests FileSystem)
endif()
