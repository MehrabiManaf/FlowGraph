# SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
# SPDX-License-Identifier: GPL-3.0-only
# flowstudio: FlowGraph Studio, the editor and debugger of the standard applications, on GLWidgets (no Qt).
add_executable(flowstudio main.cpp ProjectBrowser.cpp Tutorials.cpp TutorialDemo.cpp TutorialSamples.cpp TutorialPractice.cpp)
target_sources(flowstudio PRIVATE ExtensionManager.cpp)
target_link_libraries(flowstudio PRIVATE FlowGraphGLEditor FlowGraph::ExtensionManager)
target_include_directories(flowstudio PRIVATE "${PROJECT_SOURCE_DIR}/Core/Source" "${CMAKE_CURRENT_BINARY_DIR}")

# Keep the examples available in standalone and installed copies of FlowStudio.
set(tutorial_documents "")
foreach(sample IN ITEMS DiceRoller.flow GemVault.flow ClickCounter.flowui TicketBooth.flowui WaveMonitor.flowui)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/TutorialSamples/${sample}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    get_filename_component(name "${sample}" NAME_WE)
    file(READ "${source}" document)
    string(APPEND tutorial_documents "inline constexpr std::string_view ${name} = R\"flow_sample(${document})flow_sample\";\n")
    if(FG_BUILD_TESTS)
        if(sample MATCHES "\\.flow$")
            add_test(NAME Tutorial${name} COMMAND flow --check "${source}")
        elseif(TARGET flowgui)
            add_test(NAME Tutorial${name} COMMAND flowgui --check "${source}")
        endif()
    endif()
endforeach()
configure_file(TutorialDocuments.hpp.in TutorialDocuments.hpp @ONLY)

# The browser opens editable copies of the same projects shipped in examples/.
set(browser_projects Examples/Scripts/hello.flow Examples/Scripts/fizzbuzz.flow
    Examples/Scripts/fibonacci.flow Examples/Scripts/inventory.flow)
if(TARGET FlowGUI::Designer)
    list(APPEND browser_projects FlowGUI/examples/TrailJournal.flowui
        FlowGUI/examples/Charts.flowui FlowGUI/examples/TicketDesks.flowui)
    if(TARGET FileSystem)
        list(APPEND browser_projects FlowGUI/examples/DiskAnalyser.flowui FlowGUI/examples/TextFileCompare.flowui)
        add_dependencies(flowstudio FileSystem)
        target_compile_definitions(flowstudio PRIVATE FG_STUDIO_FILESYSTEM=1)
    endif()
endif()
set(example_documents "")
foreach(project IN LISTS browser_projects)
    set(source "${PROJECT_SOURCE_DIR}/${project}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    get_filename_component(name "${source}" NAME_WE)
    get_filename_component(file "${source}" NAME)
    file(READ "${source}" document)
    # Keep individual raw literals below the MSVC limit even for larger graphs.
    string(REPLACE "\n" "\n)flow_example\"\nR\"flow_example(" document "${document}")
    string(APPEND example_documents
        "inline constexpr Project ${name}{\"${file}\", R\"flow_example(${document})flow_example\"};\n")
    if(FG_BUILD_TESTS AND project MATCHES "\\.flow$")
        add_test(NAME Example${name} COMMAND flow --check "${source}")
    endif()
endforeach()
configure_file(ExampleDocuments.hpp.in ExampleDocuments.hpp @ONLY)

if(TARGET FlowGUI::Designer)
    target_link_libraries(flowstudio PRIVATE FlowGUI::Designer)
    target_compile_definitions(flowstudio PRIVATE FG_STUDIO_FLOWGUI=1)
endif()
target_compile_definitions(flowstudio PRIVATE FG_VERSION="${PROJECT_VERSION}")     # flowstudio --version
if(WIN32)
    enable_language(RC)
    target_sources(flowstudio PRIVATE FileTypesWindows.cpp Branding/FlowStudio.rc)
    target_link_libraries(flowstudio PRIVATE advapi32 shell32)
    target_compile_definitions(flowstudio PRIVATE
        $<$<COMPILE_LANGUAGE:RC>:FG_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}>
        $<$<COMPILE_LANGUAGE:RC>:FG_VERSION_MINOR=${PROJECT_VERSION_MINOR}>
        $<$<COMPILE_LANGUAGE:RC>:FG_VERSION_PATCH=${PROJECT_VERSION_PATCH}>)
    # Resource compilers resolve ICON filenames through their include paths.
    target_include_directories(flowstudio PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Branding")
    set_property(SOURCE Branding/FlowStudio.rc APPEND PROPERTY OBJECT_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/Branding/flowstudio.ico"
        "${CMAKE_CURRENT_SOURCE_DIR}/Branding/flow-script.ico"
        "${CMAKE_CURRENT_SOURCE_DIR}/Branding/flow-form.ico")
    # a window, no console; main() still the entry point
    set_target_properties(flowstudio PROPERTIES WIN32_EXECUTABLE ON)
    if(MSVC)
        target_link_options(flowstudio PRIVATE /ENTRY:mainCRTStartup)
    endif()
endif()
