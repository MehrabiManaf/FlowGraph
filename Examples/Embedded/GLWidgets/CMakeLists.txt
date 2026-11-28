# SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
# SPDX-License-Identifier: GPL-3.0-only
add_executable(embedded_example_gl main.cpp MessageTables.cpp ../Source/MessageScripting.cpp)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS fa.json ../Translations/messages_fa.json)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/fa.json" HOST_TEXTS)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../Translations/messages_fa.json" NODE_TEXTS)
configure_file(Catalogs.hpp.in Catalogs.hpp @ONLY)
target_include_directories(embedded_example_gl PRIVATE ../Source "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(embedded_example_gl PRIVATE FlowGraphGLEditor)
if(FG_BUILD_TESTS)
    add_test(NAME EmbeddedExampleGL COMMAND embedded_example_gl --selftest)
endif()
