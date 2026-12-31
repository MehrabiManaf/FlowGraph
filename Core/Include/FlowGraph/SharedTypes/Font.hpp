// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraph/Export.hpp>
#include <cstdint>
#include <string>
#include <string_view>

namespace fg {
// Device-independent description. Size zero inherits the widget theme (16 for a drawing).
struct FG_CORE_EXPORT Font {
    double size = 0;
    bool bold = false, italic = false, underline = false, strikeout = false;
    std::string file;
    std::int64_t face = 0;

    void validate() const;
    std::string text() const;
    static Font parse(std::string_view text);
    friend bool operator==(const Font&, const Font&) = default;
};
} // namespace fg
