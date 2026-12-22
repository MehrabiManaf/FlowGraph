// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "PluginForms.hpp"

namespace flowgui {
// The slot belongs to the receiving form. The control ID belongs to its embedded definition.
// Display names never participate in the event key.
struct EmbeddedEvent {
    std::string control, label, origin;
    const char* event;
    std::vector<std::pair<std::string, std::string>> parameters;
};
using EmbeddedEvents = std::map<std::string, EmbeddedEvent>;
EmbeddedEvents embeddedEvents(const FormProject&, const PluginForms&, const std::string& active = {}, const Form* edited = nullptr);
void bindEmbeddedEvent(fg::Registry&, const std::string& key, const EmbeddedEvent&);
bool hasLocalActions(const FormItem&);
}
