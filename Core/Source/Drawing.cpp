// SPDX-License-Identifier: MIT
#include "DrawingCommands.hpp"
#include <FlowGraph/Encoding.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <unordered_map>

namespace fg {
namespace {

float coordinate(double number) {
    if (!std::isfinite(number) || std::abs(number) > 1e8) throw ScriptError("Invalid drawing coordinate.");
    return static_cast<float>(number);
}

std::optional<std::uint32_t> colorValue(std::string_view text) {
    if (text.empty()) return {};
    if (text.starts_with('#')) text.remove_prefix(1);
    std::uint32_t value = 0;
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value, 16);
    if (text.size() != 6 || result.ec != std::errc{} || result.ptr != end)
        throw ScriptError("Use a color in #RRGGBB format.");
    return value;
}

std::string mediaType(const Image& image) {
    const auto format = image.format();
    if (format == "PNG") return "image/png";
    if (format == "JPEG") return "image/jpeg";
    if (format == "SVG") return "image/svg+xml";
    throw ScriptError("Draw Image requires PNG, JPEG or SVG data.");
}

std::string number(float value) {
    char buffer[48];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    return {buffer, result.ptr};
}

std::string hex(std::uint32_t color) {
    std::string result = "#000000";
    for (int i = 6; i > 0; --i, color >>= 4) result[i] = "0123456789ABCDEF"[color & 15];
    return result;
}

} // namespace

Drawing::Shape Drawing::Shape::rectangle(double x, double y, double w, double h, std::string_view color) {
    return {Kind::Rectangle, coordinate(x), coordinate(y), std::abs(coordinate(w)), std::abs(coordinate(h)), colorValue(color), {}};
}

Drawing::Shape Drawing::Shape::circle(double x, double y, double radius, std::string_view color) {
    return {Kind::Circle, coordinate(x), coordinate(y), std::abs(coordinate(radius)), 0, colorValue(color), {}};
}

Drawing::Shape Drawing::Shape::line(double x1, double y1, double x2, double y2, std::string_view color) {
    return {Kind::Line, coordinate(x1), coordinate(y1), coordinate(x2), coordinate(y2), colorValue(color), {}};
}

Drawing::Shape Drawing::Shape::picture(double x, double y, double w, double h, std::shared_ptr<const Image> image) {
    if (!image) throw ScriptError("Draw Image needs an image.");
    mediaType(*image);
    if (w <= 0 || h <= 0) throw ScriptError("Image width and height must be positive.");
    return {Kind::Image, coordinate(x), coordinate(y), coordinate(w), coordinate(h), {}, std::move(image)};
}

struct Drawing::Data {
    std::vector<Entry> entries;
    std::unordered_map<std::string, std::size_t> indices;
};

Drawing::Data& Drawing::write() {
    if (!data_) data_ = std::make_shared<Data>();
    else if (data_.use_count() > 1) data_ = std::make_shared<Data>(*data_);
    return *data_;
}

bool Drawing::set(std::string key, Shape shape) {
    if (shape.kind == Shape::Kind::Image && !shape.image) throw ScriptError("Draw Image needs an image.");
    if (key.empty()) key = "Shape";
    if (data_) {
        const auto it = data_->indices.find(key);
        if (it != data_->indices.end()) {
            const auto index = it->second;
            if (data_->entries[index].shape == shape) return false;
            write().entries[index].shape = std::move(shape);
            return true;
        }
    }
    auto& data = write();
    data.indices.emplace(key, data.entries.size());
    data.entries.push_back({std::move(key), std::move(shape)});
    return true;
}

bool Drawing::remove(const std::string& key) {
    if (!data_) return false;
    const auto id = key.empty() ? "Shape" : key;
    if (!data_->indices.contains(id)) return false;
    auto& data = write();
    const auto index = data.indices.extract(id).mapped();
    data.entries.erase(data.entries.begin() + static_cast<std::ptrdiff_t>(index));
    for (auto i = index; i < data.entries.size(); ++i) data.indices.at(data.entries[i].key) = i;
    return true;
}

bool Drawing::clear() {
    if (!count()) return false;
    data_.reset();
    return true;
}

std::span<const Drawing::Entry> Drawing::entries() const {
    return data_ ? std::span<const Entry>(data_->entries) : std::span<const Entry>{};
}

std::int64_t Drawing::count() const { return static_cast<std::int64_t>(entries().size()); }

void Drawing::setExportAccent(std::string_view color) {
    exportAccent_ = colorValue(color).value_or(0x2385D9);
}

std::shared_ptr<Image> Drawing::toImage(std::int64_t width, std::int64_t height) const {
    using Kind = Shape::Kind;
    if (width < 0 || height < 0) throw ScriptError("Image dimensions cannot be negative.");
    float right = 1, bottom = 1;
    std::string body;
    for (const auto& entry : entries()) {
        const auto& s = entry.shape;
        const auto x = number(s.x), y = number(s.y), a = number(s.a), b = number(s.b);
        const auto color = hex(s.rgb.value_or(exportAccent_));
        if (s.kind == Kind::Line) {
            right = std::max(right, std::max(s.x, s.a) + 1);
            bottom = std::max(bottom, std::max(s.y, s.b) + 1);
            body += "<line x1='" + x + "' y1='" + y + "' x2='" + a + "' y2='" + b + "' stroke='" + color + "' stroke-width='2'/>";
        } else if (s.kind == Kind::Circle) {
            right = std::max(right, s.x + s.a);
            bottom = std::max(bottom, s.y + s.a);
            body += "<circle cx='" + x + "' cy='" + y + "' r='" + a + "' fill='" + color + "'/>";
        } else {
            right = std::max(right, s.x + s.a);
            bottom = std::max(bottom, s.y + s.b);
            const auto box = " x='" + x + "' y='" + y + "' width='" + a + "' height='" + b + "'";
            if (s.kind == Kind::Rectangle) body += "<rect" + box + " fill='" + color + "'/>";
            else if (s.image) {
                body += "<image" + box + " preserveAspectRatio='none' xlink:href='data:" + mediaType(*s.image) + ";base64,";
                body += base64Encode(s.image->bytes().view());
                body += "'/>";
            }
        }
    }
    const auto w = std::to_string(width ? width : static_cast<std::int64_t>(std::ceil(right)));
    const auto h = std::to_string(height ? height : static_cast<std::int64_t>(std::ceil(bottom)));
    auto svg = "<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink' width='" + w +
               "' height='" + h + "' viewBox='0 0 " + w + " " + h + "'>";
    svg += body;
    svg += "</svg>";
    return std::make_shared<Image>(Bytes(std::move(svg)));
}

void registerDrawingNodes(Registry& registry) {
    auto methods = registry.registerClass<Drawing>("Drawing", "Media");
    methods.constructor<>()
        .doc("An ordered collection of shapes. Reuse a key to update a shape in place.")
        .toString([](const Drawing& drawing) { return "Drawing (" + std::to_string(drawing.count()) + ")"; })
        .method("Get Shape Count", &Drawing::count)
        .method("Remove Shape", [](Drawing& d, const std::string& key) { d.remove(key); }, {"Key"})
        .method("Clear", [](Drawing& d) { d.clear(); })
        .method("To Image", &Drawing::toImage, {"Width", "Height"})
        .describe("Create an SVG image. Zero width or height fits that dimension from the origin.");
    bindDrawingCommands(methods, [](Drawing& drawing, std::string key, Drawing::Shape shape) {
        drawing.set(std::move(key), std::move(shape));
    });
}

} // namespace fg
