# SPDX-License-Identifier: MIT
# ThorVG's upstream build uses Meson. Build the CPU renderer with the same SVG and embedded image support as Studio.
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(thorvg
    URL      https://github.com/thorvg/thorvg/archive/refs/tags/v1.1.3.tar.gz
    URL_HASH SHA256=BA9957AEEADB4151D4486F11C638AE118C00210FA4906DAA7B30143AA341E690
    SOURCE_SUBDIR none)
FetchContent_MakeAvailable(thorvg)
set(GRAPHICS_THORVG_CONFIG ${CMAKE_CURRENT_BINARY_DIR}/thorvg-config)
string(CONCAT graphics_config
    "#pragma once\n"
    "#define THORVG_VERSION_STRING \"1.1.3\"\n"
    "#define THORVG_CPU_ENGINE_SUPPORT 1\n"
    "#define THORVG_SVG_LOADER_SUPPORT 1\n"
    "#define THORVG_PNG_LOADER_SUPPORT 1\n"
    "#define THORVG_JPG_LOADER_SUPPORT 1\n"
    "#ifndef WIN32_LEAN_AND_MEAN\n#define WIN32_LEAN_AND_MEAN 1\n#endif\n")
file(CONFIGURE OUTPUT "${GRAPHICS_THORVG_CONFIG}/config.h" CONTENT "${graphics_config}")
set(GRAPHICS_THORVG_SRC ${thorvg_SOURCE_DIR}/src)
file(GLOB GRAPHICS_THORVG_SOURCES
    ${GRAPHICS_THORVG_SRC}/common/*.cpp
    ${GRAPHICS_THORVG_SRC}/renderer/*.cpp
    ${GRAPHICS_THORVG_SRC}/renderer/cpu_engine/*.cpp
    ${GRAPHICS_THORVG_SRC}/loaders/png/*.cpp
    ${GRAPHICS_THORVG_SRC}/loaders/jpg/*.cpp
    ${GRAPHICS_THORVG_SRC}/loaders/svg/*.cpp
    ${GRAPHICS_THORVG_SRC}/loaders/raw/*.cpp)
# its SIMD raster is built with SIMD flags or not at all (Meson's way)
list(REMOVE_ITEM GRAPHICS_THORVG_SOURCES ${GRAPHICS_THORVG_SRC}/renderer/cpu_engine/tvgSwRasterSimd.cpp)
add_library(graphics_thorvg STATIC ${GRAPHICS_THORVG_SOURCES})
target_include_directories(graphics_thorvg SYSTEM PUBLIC ${thorvg_SOURCE_DIR}/inc)
target_include_directories(graphics_thorvg PRIVATE ${GRAPHICS_THORVG_CONFIG} ${GRAPHICS_THORVG_SRC}/common ${GRAPHICS_THORVG_SRC}/renderer
    ${GRAPHICS_THORVG_SRC}/renderer/cpu_engine ${GRAPHICS_THORVG_SRC}/loaders ${GRAPHICS_THORVG_SRC}/loaders/svg ${GRAPHICS_THORVG_SRC}/loaders/raw
    ${GRAPHICS_THORVG_SRC}/loaders/png ${GRAPHICS_THORVG_SRC}/loaders/jpg)
target_compile_definitions(graphics_thorvg PUBLIC TVG_STATIC PRIVATE $<$<PLATFORM_ID:Windows>:NOMINMAX>)
set_property(TARGET graphics_thorvg PROPERTY COMPILE_OPTIONS "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-w>")
