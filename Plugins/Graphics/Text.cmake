# SPDX-License-Identifier: MIT
# Only the shaping libraries are needed for a headless build. Keep the same
# versions as GLWidgets and share its targets whenever Studio is built.
if(TARGET glw_harfbuzz AND TARGET glw_sheenbidi)
    target_link_libraries(Graphics PRIVATE glw_harfbuzz glw_sheenbidi)
else()
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    enable_language(C)
    FetchContent_Declare(harfbuzz
        URL https://github.com/harfbuzz/harfbuzz/releases/download/14.6.0/harfbuzz-14.6.0.tar.xz
        URL_HASH SHA256=D07A007327277708A2A73AE437887CDBAF282937F6D03CA5467723E9099AF586
        SOURCE_SUBDIR none)
    set(SB_CONFIG_UNITY ON CACHE BOOL "" FORCE)
    FetchContent_Declare(SheenBidi
        URL https://github.com/Tehreer/SheenBidi/archive/refs/tags/v3.0.0.tar.gz
        URL_HASH SHA256=86C56014034739BA39A24C23EB00323B0BF6F737354F665786015FCA842AF786)
    FetchContent_MakeAvailable(harfbuzz SheenBidi)
    # SheenBidi 3.0 uses stringLength only in debug assertions.
    if(MSVC)
        target_compile_options(SheenBidi PRIVATE /wd4189)
    else()
        target_compile_options(SheenBidi PRIVATE -Wno-unused-variable -Wno-unused-function)
    endif()
    add_library(graphics_harfbuzz STATIC ${harfbuzz_SOURCE_DIR}/src/harfbuzz.cc)
    target_include_directories(graphics_harfbuzz SYSTEM PUBLIC ${harfbuzz_SOURCE_DIR}/src)
    target_compile_features(graphics_harfbuzz PRIVATE cxx_std_17)
    # Let HarfBuzz release process caches when the runtime unloads Graphics.
    # Its platform checks select where exit callbacks are safe in shared libraries.
    target_compile_definitions(graphics_harfbuzz PRIVATE HAVE_ATEXIT=1)
    if(MSVC)
        set_property(TARGET graphics_harfbuzz PROPERTY COMPILE_OPTIONS /bigobj /utf-8)
    else()
        set_property(TARGET graphics_harfbuzz PROPERTY COMPILE_OPTIONS -w)
    endif()
    target_link_libraries(Graphics PRIVATE graphics_harfbuzz SheenBidi::SheenBidi)
    if(FG_INSTALL)
        install(FILES "${harfbuzz_SOURCE_DIR}/COPYING" DESTINATION ${CMAKE_INSTALL_DOCDIR}/Graphics RENAME HarfBuzz.txt COMPONENT FlowGraph)
        install(FILES "${sheenbidi_SOURCE_DIR}/LICENSE" DESTINATION ${CMAKE_INSTALL_DOCDIR}/Graphics RENAME SheenBidi.txt COMPONENT FlowGraph)
    endif()
endif()

set(glw "${PROJECT_SOURCE_DIR}/ThirdParty/GLWidgets")
set(font "${glw}/Library/Fonts/Vazirmatn-Regular.ttf")
if(EXISTS "${font}")
    set(embedded "${CMAKE_CURRENT_BINARY_DIR}/DrawingFont.cpp")
    add_custom_command(OUTPUT "${embedded}"
        COMMAND ${CMAKE_COMMAND} "-DINPUT=${font}" "-DOUTPUT=${embedded}"
            -DNAMESPACE=graphics -DNAME=drawingFont -P "${glw}/cmake/EmbedFile.cmake"
        DEPENDS "${font}" "${glw}/cmake/EmbedFile.cmake" VERBATIM)
    target_sources(Graphics PRIVATE "${embedded}")
    target_compile_definitions(Graphics PRIVATE FG_DRAWING_FONT)
    if(FG_INSTALL AND NOT TARGET GLWidgets)
        install(FILES "${glw}/Library/Fonts/Vazirmatn-OFL.txt" DESTINATION ${CMAKE_INSTALL_DOCDIR}/Graphics COMPONENT FlowGraph)
    endif()
endif()
