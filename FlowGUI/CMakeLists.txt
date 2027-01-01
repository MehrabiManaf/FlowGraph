# SPDX-License-Identifier: MIT
add_library(FlowGUIRuntime STATIC src/BasicControls.cpp src/Components.cpp src/Controls.cpp src/Dashboard.cpp src/Desktop.cpp src/Editors.cpp src/DisplayControls.cpp src/Dialogs.cpp src/Form.cpp src/FormProject.cpp src/FormWindows.cpp src/FormLayoutView.cpp src/InitialText.cpp src/InputControls.cpp src/PluginForms.cpp src/Runtime.cpp)
add_library(FlowGUI::Runtime ALIAS FlowGUIRuntime)
target_link_libraries(FlowGUIRuntime PUBLIC FlowGraph::Core FlowGraph::Extensions GLWidgets::GLWidgets)
target_include_directories(FlowGUIRuntime PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src"
                                         PRIVATE "${PROJECT_SOURCE_DIR}/Core/Source")

if(TARGET FlowGraphGLEditor)
    add_library(FlowGUIDesigner STATIC src/Designer.cpp src/FormWorkspace.cpp src/InitialTextEditor.cpp src/Inspector.cpp)
    add_library(FlowGUI::Designer ALIAS FlowGUIDesigner)
    target_link_libraries(FlowGUIDesigner PUBLIC FlowGUI::Runtime FlowGraphGLEditor)
    target_include_directories(FlowGUIDesigner PRIVATE "${PROJECT_SOURCE_DIR}/Core/Source")
endif()

add_subdirectory("${PROJECT_SOURCE_DIR}/Apps/FlowGUI" "${CMAKE_CURRENT_BINARY_DIR}/runner")

if(FG_BUILD_TESTS)
    foreach(example Dashboard NestedDashboard ControlDashboard Charts Events TrailJournal SignalDesk TicketDesks SharedCharts
                    ReadingList InlineText)
        add_test(NAME FlowGUI${example} COMMAND flowgui --check "${CMAKE_CURRENT_SOURCE_DIR}/examples/${example}.flowui")
    endforeach()
    if(TARGET FileSystem)
        add_test(NAME FlowGUIComponents COMMAND flowgui --check "${CMAKE_CURRENT_SOURCE_DIR}/examples/Components/Workspace.flowui")
        add_test(NAME FlowGUIMark COMMAND flowgui --check "${CMAKE_CURRENT_SOURCE_DIR}/examples/Components/Mark.flowui")
        add_test(NAME FlowGUISignalBoard COMMAND flowgui --check "${CMAKE_CURRENT_SOURCE_DIR}/examples/SignalBoard.flowui")
        add_subdirectory(examples/SignalPlugin)
        add_executable(FlowGUIFormTests tests/FormTests.cpp)
        target_link_libraries(FlowGUIFormTests PRIVATE FlowGUI::Runtime)
        if(TARGET FlowGUIDesigner)
            target_link_libraries(FlowGUIFormTests PRIVATE FlowGUI::Designer)
            target_compile_definitions(FlowGUIFormTests PRIVATE FLOWGUI_TEST_DESIGNER)
        endif()
        add_dependencies(FlowGUIFormTests FileSystem Signal SignalUI)
        if(TARGET SignalPackage)
            add_dependencies(FlowGUIFormTests fgext-check)
        endif()
        add_test(NAME FlowGUIFormTests COMMAND FlowGUIFormTests "$<TARGET_FILE_DIR:FlowGUIFormTests>/plugins"
            "${CMAKE_CURRENT_SOURCE_DIR}/examples/FileDashboard.flowui" "${CMAKE_CURRENT_SOURCE_DIR}/examples/NestedDashboard.flowui"
            "${CMAKE_CURRENT_SOURCE_DIR}/examples/ControlDashboard.flowui" "${CMAKE_CURRENT_SOURCE_DIR}/examples/Dashboard.flowui"
            "${CMAKE_CURRENT_SOURCE_DIR}/examples/Charts.flowui" "${CMAKE_CURRENT_SOURCE_DIR}/examples/Events.flowui"
            "$<TARGET_FILE_DIR:Signal>")
        add_test(NAME FlowGUIFileDashboard COMMAND flowgui --check "${CMAKE_CURRENT_SOURCE_DIR}/examples/FileDashboard.flowui")
        add_test(NAME FlowGUIDiskAnalyser COMMAND flowgui --check "${CMAKE_CURRENT_SOURCE_DIR}/examples/DiskAnalyser.flowui")
        add_test(NAME FlowGUITextFileCompare COMMAND flowgui --check "${CMAKE_CURRENT_SOURCE_DIR}/examples/TextFileCompare.flowui")
    endif()
endif()
