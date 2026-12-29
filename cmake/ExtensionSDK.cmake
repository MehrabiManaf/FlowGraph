# SPDX-License-Identifier: MIT
# Keep the SDK independent of the applications and of the optional Qt export.
set(sdk_component COMPONENT FlowGraphSDK EXCLUDE_FROM_ALL)
if(UNIX)
    file(RELATIVE_PATH sdk_lib "/${CMAKE_INSTALL_BINDIR}" "/${CMAKE_INSTALL_LIBDIR}")
    if(APPLE)
        set_property(TARGET fgext-check PROPERTY INSTALL_RPATH "@loader_path/${sdk_lib}")
    else()
        set_property(TARGET fgext-check PROPERTY INSTALL_RPATH "$ORIGIN/${sdk_lib}")
    endif()
endif()
install(TARGETS FlowGraphCore fgext-check EXPORT FlowGraphSDKTargets
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} ${sdk_component}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} ${sdk_component}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} ${sdk_component})
install(DIRECTORY Core/Include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} ${sdk_component})
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/Core/Include/FlowGraph/Export.hpp"
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/FlowGraph ${sdk_component})
# CMake generates the export files by destination and filename, even for
# separate components. Keep the application export independent.
install(EXPORT FlowGraphSDKTargets NAMESPACE FlowGraph::
    DESTINATION ${FG_CMAKE_DIR} ${sdk_component})
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/FlowGraphConfig.cmake" "${CMAKE_CURRENT_BINARY_DIR}/FlowGraphConfigVersion.cmake"
    cmake/FlowGraphExtension.cmake cmake/PackageExtension.cmake DESTINATION ${FG_CMAKE_DIR} ${sdk_component})
install(DIRECTORY FlowGUI/examples/SignalPlugin/ DESTINATION examples/Signal ${sdk_component}
    FILES_MATCHING PATTERN "CMakeLists.txt" PATTERN "*.cpp" PATTERN "*.flow" PATTERN "*.flowui"
    PATTERN "*.svg" PATTERN "extension.json.in")
install(DIRECTORY Examples/Extensions/Temperature DESTINATION examples ${sdk_component}
    FILES_MATCHING PATTERN "CMakeLists.txt" PATTERN "*.cpp" PATTERN "*.flow" PATTERN "extension.json.in")
install(FILES cmake/ExtensionCI.yml DESTINATION templates ${sdk_component})
install(FILES Docs/ExtensionSDK.md DESTINATION . RENAME README.md ${sdk_component})
install(FILES Docs/ExtensionManifest.md DESTINATION Docs ${sdk_component})
install(FILES LICENSE DESTINATION . ${sdk_component})
install(FILES LICENSES/MIT.txt LICENSES/GPL-3.0.txt DESTINATION LICENSES ${sdk_component})
if(MSVC AND CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
    install(PROGRAMS ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} DESTINATION ${CMAKE_INSTALL_BINDIR} ${sdk_component})
endif()
add_custom_target(FlowGraphSDK
    COMMAND "${CMAKE_COMMAND}" --install "${CMAKE_CURRENT_BINARY_DIR}" --config "$<CONFIG>"
        --prefix "${CMAKE_CURRENT_BINARY_DIR}/sdk/$<CONFIG>" --component FlowGraphSDK
    DEPENDS fgext-check FlowGraphCore VERBATIM)

if(FG_BUILD_TESTS AND TARGET SignalPackage)
    add_test(NAME ExtensionSDK COMMAND "${CMAKE_COMMAND}"
        "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}" "-DCONFIG=$<CONFIG>" "-DGENERATOR=${CMAKE_GENERATOR}"
        "-DPLATFORM=${CMAKE_GENERATOR_PLATFORM}" "-DTOOLSET=${CMAKE_GENERATOR_TOOLSET}"
        "-DCXX=${CMAKE_CXX_COMPILER}" "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
        "-DPACKAGE_DIR=${FG_CMAKE_DIR}" "-DBINDIR=${CMAKE_INSTALL_BINDIR}" "-DCMAKE_EXECUTABLE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
        "-DFLOW=$<TARGET_FILE:flow>" "-DFLOWGUI=$<TARGET_FILE:flowgui>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/ExtensionSDK.cmake")
endif()
