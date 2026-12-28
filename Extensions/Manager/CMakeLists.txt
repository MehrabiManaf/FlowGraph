# SPDX-License-Identifier: MIT
# Only Studio and its installer tests need ZIP and SHA-256 support.
enable_language(C)
include(FetchContent)
FetchContent_Declare(fg_miniz URL https://codeload.github.com/richgel999/miniz/tar.gz/refs/tags/3.1.0
    URL_HASH SHA256=09569FC19D060AC9F5999BA9356728C2494EBE6A24AC0EB0A6B6AE3D396CFEA6
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE SOURCE_SUBDIR flowgraph-no-subproject)
FetchContent_Declare(fg_picosha URL https://codeload.github.com/okdshin/PicoSHA2/tar.gz/refs/tags/v1.0.1
    URL_HASH SHA256=9983136544234E573FE07CC1A22FDF978AD7979043E7BE2E9082F6D4991FF8A8
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE SOURCE_SUBDIR flowgraph-no-subproject)
FetchContent_MakeAvailable(fg_miniz fg_picosha)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/miniz_export.h" "#define MINIZ_EXPORT\n")
add_library(fg_archive STATIC ${fg_miniz_SOURCE_DIR}/miniz.c ${fg_miniz_SOURCE_DIR}/miniz_tinfl.c ${fg_miniz_SOURCE_DIR}/miniz_zip.c)
target_include_directories(fg_archive SYSTEM PUBLIC "${fg_miniz_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(fg_archive PUBLIC MINIZ_NO_STDIO MINIZ_NO_DEFLATE_APIS MINIZ_NO_ZLIB_APIS MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
set_property(TARGET fg_archive PROPERTY COMPILE_OPTIONS "")
add_library(FlowGraphExtensionManager STATIC Install.cpp)
add_library(FlowGraph::ExtensionManager ALIAS FlowGraphExtensionManager)
target_link_libraries(FlowGraphExtensionManager PUBLIC FlowGraph::Extensions PRIVATE fg_archive)
target_include_directories(FlowGraphExtensionManager PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" PRIVATE "${PROJECT_SOURCE_DIR}/Core/Source")
target_include_directories(FlowGraphExtensionManager SYSTEM PRIVATE "${fg_picosha_SOURCE_DIR}")
if(FG_INSTALL)
    install(FILES "${fg_miniz_SOURCE_DIR}/LICENSE" DESTINATION "share/doc/FlowGraph" RENAME miniz-LICENSE.txt COMPONENT FlowGraph)
    install(FILES "${fg_picosha_SOURCE_DIR}/LICENSE" DESTINATION "share/doc/FlowGraph" RENAME PicoSHA2-LICENSE.txt COMPONENT FlowGraph)
endif()
if(FG_BUILD_TESTS AND TARGET SignalPackage)
    add_executable(ExtensionManagerTests Tests.cpp)
    target_link_libraries(ExtensionManagerTests PRIVATE FlowGraph::ExtensionManager)
    add_test(NAME ExtensionManagerTests COMMAND ${CMAKE_COMMAND}
        "-DPACKAGE=${PROJECT_BINARY_DIR}/FlowGUI/examples/SignalPlugin/package/$<CONFIG>"
        "-DPANEL=${PROJECT_SOURCE_DIR}/FlowGUI/examples/SignalPlugin/Panel.flowui"
        "-DTEST=$<TARGET_FILE:ExtensionManagerTests>" "-DFLOW=$<TARGET_FILE:flow>" "-DGUI=$<TARGET_FILE:flowgui>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/TestStore.cmake")
    set_tests_properties(ExtensionManagerTests PROPERTIES FIXTURES_REQUIRED signal_extension)
endif()
