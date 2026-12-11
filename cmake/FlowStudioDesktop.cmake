# SPDX-License-Identifier: MIT
set(studio_dir "${CMAKE_CURRENT_SOURCE_DIR}/Apps/Studio")
set(desktop_id io.github.MehrabiManaf.FlowGraph)
set(FLOWSTUDIO_MIME_TYPES "application/x-flowgraph-script;")
if(TARGET FlowGUI::Designer)
    string(APPEND FLOWSTUDIO_MIME_TYPES "application/x-flowgraph-form;")
endif()
file(RELATIVE_PATH FLOWSTUDIO_DATA_FROM_BIN "${CMAKE_INSTALL_FULL_BINDIR}" "${CMAKE_INSTALL_FULL_DATADIR}")
configure_file("${studio_dir}/Desktop/${desktop_id}.desktop.in" "${CMAKE_BINARY_DIR}/${desktop_id}.desktop"
               @ONLY NEWLINE_STYLE UNIX)
configure_file("${studio_dir}/Desktop/flowstudio-desktop.in" "${CMAKE_BINARY_DIR}/flowstudio-desktop"
               @ONLY NEWLINE_STYLE UNIX)

install(PROGRAMS "${CMAKE_BINARY_DIR}/flowstudio-desktop" DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT FlowGraph)
install(FILES "${CMAKE_BINARY_DIR}/${desktop_id}.desktop" DESTINATION "${CMAKE_INSTALL_DATADIR}/applications" COMPONENT FlowGraph)
install(FILES "${studio_dir}/Desktop/${desktop_id}.xml" DESTINATION "${CMAKE_INSTALL_DATADIR}/mime/packages" COMPONENT FlowGraph)
install(FILES "${studio_dir}/Branding/flowstudio.svg" DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
        RENAME "${desktop_id}.svg" COMPONENT FlowGraph)
install(FILES "${studio_dir}/Branding/flow-script.svg" DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/mimetypes"
        RENAME "application-x-flowgraph-script.svg" COMPONENT FlowGraph)
install(FILES "${studio_dir}/Branding/flow-form.svg" DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/mimetypes"
        RENAME "application-x-flowgraph-form.svg" COMPONENT FlowGraph)
