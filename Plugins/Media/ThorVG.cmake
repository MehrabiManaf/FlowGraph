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
set(MEDIA_THORVG_CONFIG ${CMAKE_CURRENT_BINARY_DIR}/thorvg-config)
string(CONCAT media_config
    "#pragma once\n"
    "#define THORVG_VERSION_STRING \"1.1.3\"\n"
    "#define THORVG_CPU_ENGINE_SUPPORT 1\n"
    "#define THORVG_SVG_LOADER_SUPPORT 1\n"
    "#define THORVG_PNG_LOADER_SUPPORT 1\n"
    "#define THORVG_JPG_LOADER_SUPPORT 1\n"
    "#ifndef WIN32_LEAN_AND_MEAN\n#define WIN32_LEAN_AND_MEAN 1\n#endif\n")
file(CONFIGURE OUTPUT "${MEDIA_THORVG_CONFIG}/config.h" CONTENT "${media_config}")
set(MEDIA_THORVG_SRC ${thorvg_SOURCE_DIR}/src)
file(GLOB MEDIA_THORVG_SOURCES
    ${MEDIA_THORVG_SRC}/common/*.cpp
    ${MEDIA_THORVG_SRC}/renderer/*.cpp
    ${MEDIA_THORVG_SRC}/renderer/cpu_engine/*.cpp
    ${MEDIA_THORVG_SRC}/loaders/png/*.cpp
    ${MEDIA_THORVG_SRC}/loaders/jpg/*.cpp
    ${MEDIA_THORVG_SRC}/loaders/svg/*.cpp
    ${MEDIA_THORVG_SRC}/loaders/raw/*.cpp)
# its SIMD raster is built with SIMD flags or not at all (Meson's way)
list(REMOVE_ITEM MEDIA_THORVG_SOURCES ${MEDIA_THORVG_SRC}/renderer/cpu_engine/tvgSwRasterSimd.cpp)
add_library(media_thorvg STATIC ${MEDIA_THORVG_SOURCES})
target_include_directories(media_thorvg SYSTEM PUBLIC ${thorvg_SOURCE_DIR}/inc)
target_include_directories(media_thorvg PRIVATE ${MEDIA_THORVG_CONFIG} ${MEDIA_THORVG_SRC}/common ${MEDIA_THORVG_SRC}/renderer
    ${MEDIA_THORVG_SRC}/renderer/cpu_engine ${MEDIA_THORVG_SRC}/loaders ${MEDIA_THORVG_SRC}/loaders/svg ${MEDIA_THORVG_SRC}/loaders/raw
    ${MEDIA_THORVG_SRC}/loaders/png ${MEDIA_THORVG_SRC}/loaders/jpg)
target_compile_definitions(media_thorvg PUBLIC TVG_STATIC PRIVATE $<$<PLATFORM_ID:Windows>:NOMINMAX>)
set_property(TARGET media_thorvg PROPERTY COMPILE_OPTIONS "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-w>")
