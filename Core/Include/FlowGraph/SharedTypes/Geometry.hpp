// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraph/Export.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fg {
struct Point2D {
    double x = 0, y = 0;
    friend bool operator==(const Point2D&, const Point2D&) = default;
};

struct Size2D {
    double width = 0, height = 0;
    friend bool operator==(const Size2D&, const Size2D&) = default;
};
struct Rect2D {
    Point2D position;
    Size2D size;
    friend bool operator==(const Rect2D&, const Rect2D&) = default;
};

// Straight-alpha sRGB. A dynamic palette reference can be resolved by a
// themed view. Pixel operations require a concrete color.
struct FG_CORE_EXPORT Color {
    std::uint8_t red = 0, green = 0, blue = 0, alpha = 255;
    std::optional<std::size_t> themeIndex;
    static Color parse(std::string_view text);
    std::string text() const;
    friend bool operator==(const Color&, const Color&) = default;
};
struct Pen {
    Color color{35, 133, 217};
    float width = 2;
    friend bool operator==(const Pen&, const Pen&) = default;
};
struct Brush {
    Color color{35, 133, 217};
    friend bool operator==(const Brush&, const Brush&) = default;
};
class Registry;
class Value;
struct TypeDesc;
FG_CORE_EXPORT bool hasGeometryLiteral(const TypeDesc* type);
FG_CORE_EXPORT Value geometryLiteral(const Registry& reg, const TypeDesc* type, std::string_view text);
FG_CORE_EXPORT std::string pointText(Point2D point);
} // namespace fg
