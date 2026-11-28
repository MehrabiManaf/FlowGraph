// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "MessageScripting.hpp"
#include <GLWidgets/Widgets/Application.hpp>

namespace msgapp {
// Runs the host, optionally loading a script into its first table and capturing its window.
int showMessageTables(glw::Application& app, fg::Runtime& runtime, const std::string& path, const std::string& screenshot);
int testMessageTables(fg::Runtime& runtime);
}
