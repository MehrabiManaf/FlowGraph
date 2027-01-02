// SPDX-License-Identifier: MIT
#include <FlowGraph/SharedTypes/Drawing.hpp>
#include <FlowGraph/Registry.hpp>
#include <FlowGraph/Compiler.hpp>
#include <FlowGraph/AdvancedPins.hpp>
#include <FlowGraph/Vm.hpp>
#include "BuiltinNodes.hpp"
#include <algorithm>
#include <cmath>
#include <charconv>
#include <unordered_map>

namespace fg {

Color Color::parse(std::string_view text) {
    if (text.starts_with("theme:")) {
        text.remove_prefix(6);
        std::size_t index = 0;
        const auto end = text.data() + text.size();
        auto result = std::from_chars(text.data(), end, index);
        if (result.ec != std::errc{} || result.ptr != end) throw ScriptError("Invalid theme color index.");
        return {.themeIndex = index};
    }
    if (text.starts_with('#')) text.remove_prefix(1);
    if (text.size() != 6 && text.size() != 8) throw ScriptError("Use #RRGGBB or #RRGGBBAA for colors.");
    std::uint32_t value = 0;
    const auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, value, 16);
    if (result.ec != std::errc{} || result.ptr != end) throw ScriptError("Invalid hexadecimal color.");
    if (text.size() == 6) value = (value << 8) | 255;
    return {std::uint8_t(value >> 24), std::uint8_t(value >> 16), std::uint8_t(value >> 8), std::uint8_t(value)};
}

std::string Color::text() const {
    if (themeIndex) return "theme:" + std::to_string(*themeIndex);
    constexpr char digits[] = "0123456789ABCDEF";
    std::string value = "#";
    for (auto c : {red, green, blue, alpha}) {
        value += digits[c >> 4];
        value += digits[c & 15];
    }
    if (alpha == 255) value.resize(7);
    return value;
}

std::shared_ptr<Drawing> Drawing::onImage(const Image& image) {
    auto drawing = create();
    drawing->background_ = std::make_shared<const Image>(image);
    return drawing;
}

struct Drawing::Data {
    std::vector<Entry> entries;
    std::unordered_map<std::string, std::size_t> indices;
};

std::shared_ptr<Drawing> Drawing::create() { return std::make_shared<Drawing>(); }
std::shared_ptr<Drawing> Drawing::duplicate() const { return std::make_shared<Drawing>(*this); }

Drawing::Data& Drawing::write() {
    if (!data_) data_ = std::make_shared<Data>();
    else if (data_.use_count() > 1) data_ = std::make_shared<Data>(*data_);
    return *data_;
}

bool Drawing::set(std::string key, Shape shape) {
    return set(std::move(key), std::move(shape), {});
}

static void validateTransform(Drawing::Transform m) {
    for (float value : {m.xx, m.xy, m.yx, m.yy, m.dx, m.dy})
        if (!std::isfinite(value) || std::abs(value) > 1e8f)
            throw ScriptError("Invalid drawing transformation.");
}

bool Drawing::set(std::string key, Shape shape, Transform transform) {
    if (transform != Transform{}) validateTransform(transform);
    std::visit([](const auto& value) {
        const auto coord = [](float f) { return std::isfinite(f) && std::abs(f) <= 1e8f; };
        const auto size = [&](float f) { return coord(f) && f >= 0; };
        const auto valid = [&] {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, Line>)
                return coord(value.x1) && coord(value.y1) && coord(value.x2) && coord(value.y2) &&
                       size(value.pen.width) && value.pen.width > 0;
            else if constexpr (std::is_same_v<T, Path>)
                return value.points.size() >= (value.closed ? 3u : 2u) && size(value.pen.width) &&
                       (value.closed || value.pen.width > 0) && std::ranges::all_of(value.points, [](Point2D p) {
                           return std::isfinite(p.x) && std::isfinite(p.y) && std::abs(p.x) <= 1e8 && std::abs(p.y) <= 1e8;
                       });
            else if constexpr (std::is_same_v<T, Text>) {
                value.font.validate();
                return coord(value.x) && coord(value.y) && !value.color.themeIndex;
            } else if constexpr (std::is_same_v<T, Ellipse>)
                return coord(value.x) && coord(value.y) && size(value.rx) && size(value.ry) && size(value.border.width);
            else {
                if (!coord(value.x) || !coord(value.y) || !size(value.width) || !size(value.height)) return false;
                if constexpr (std::is_same_v<T, Picture>) return value.image && value.width > 0 && value.height > 0;
                else return size(value.radius) && size(value.border.width);
            }
        };
        if (!valid()) throw ScriptError("Invalid drawing dimensions, stroke width or image.");
    }, shape);
    if (!key.empty() && data_) {
        const auto it = data_->indices.find(key);
        if (it != data_->indices.end()) {
            const auto index = it->second;
            if (data_->entries[index].transform == transform && data_->entries[index].shape == shape) return false;
            auto& entry = write().entries[index];
            entry.shape = std::move(shape);
            entry.transform = transform;
            return true;
        }
    }
    auto& data = write();
    if (!key.empty()) data.indices.emplace(key, data.entries.size());
    data.entries.push_back({std::move(key), std::move(shape), transform});
    return true;
}

bool Drawing::remove(const std::string& key) {
    if (!data_ || !data_->indices.contains(key)) return false;
    auto& data = write();
    const auto index = data.indices.extract(key).mapped();
    data.entries.erase(data.entries.begin() + static_cast<std::ptrdiff_t>(index));
    for (auto i = index; i < data.entries.size(); ++i)
        if (!data.entries[i].key.empty()) data.indices.at(data.entries[i].key) = i;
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

void Painter::checkActive() const {
    if (finished_) throw ScriptError("This painter has already ended.");
}

void Painter::setTransform(Drawing::Transform transform, bool combine) {
    std::lock_guard guard(mutex_);
    checkActive();
    if (combine) transform = transform_ * transform;
    validateTransform(transform);
    transform_ = transform;
}

void Painter::draw(std::string key, Drawing::Shape shape) {
    bool edited;
    {
        std::lock_guard guard(mutex_);
        checkActive();
        edited = drawing_.set(std::move(key), std::move(shape), transform_);
    }
    if (edited) changed();
}
void Painter::remove(const std::string& key) {
    {
        std::lock_guard guard(mutex_);
        checkActive();
        if (!drawing_.remove(key)) return;
    }
    changed();
}
void Painter::clear() {
    {
        std::lock_guard guard(mutex_);
        checkActive();
        if (!drawing_.clear()) return;
    }
    changed();
}
void Painter::setBackground(std::shared_ptr<const Image> image) {
    {
        std::lock_guard guard(mutex_);
        checkActive();
        drawing_.background_ = std::move(image);
    }
    changed();
}
Drawing Painter::snapshot() const {
    std::lock_guard guard(mutex_);
    checkActive();
    return drawing_;
}
std::int64_t Painter::count() const {
    std::lock_guard guard(mutex_);
    checkActive();
    return drawing_.count();
}
void Painter::finish() {
    std::lock_guard guard(mutex_);
    checkActive();
    drawing_ = {};
    finished_ = true;
}

namespace {
std::string decimal(double v) {
    char buf[64];
    auto result = std::to_chars(buf, buf + sizeof buf, v);
    return {buf, result.ptr};
}
std::string sizeText(Size2D s) { return decimal(s.width) + ", " + decimal(s.height); }
std::string_view part(std::string_view& text) {
    auto end = text.find(',');
    auto field = text.substr(0, end);
    text = end == text.npos ? std::string_view{} : text.substr(end + 1);
    while (field.starts_with(' ')) field.remove_prefix(1);
    while (field.ends_with(' ')) field.remove_suffix(1);
    return field;
}
double coordinate(std::string_view& text) {
    const auto v = part(text);
    double out{};
    if (!v.empty()) {
        const auto result = std::from_chars(v.data(), v.data() + v.size(), out);
        if (result.ec == std::errc{} && result.ptr == v.data() + v.size() && std::isfinite(out)) return out;
    }
    throw ScriptError("Expected comma-separated numeric coordinates.");
}
Pen makePen(Color c, double width) {
    if (c.themeIndex) throw ScriptError("Resolve the theme color before drawing.");
    if (!std::isfinite(width) || width < 0 || width > 1e8) throw ScriptError("Invalid pen width.");
    return {c, float(width)};
}
}

void Font::validate() const {
    if (!std::isfinite(size) || size < 0 || size > 4096) throw ScriptError("Font size must be between 0 and 4096.");
    if (face < 0 || face > 65535) throw ScriptError("Invalid font face index.");
    if (file.find(char(0)) != std::string::npos) throw ScriptError("Invalid font file name.");
}

std::string Font::text() const {
    std::string value = decimal(size);
    if (bold) value += ", Bold";
    if (italic) value += ", Italic";
    if (underline) value += ", Underline";
    if (strikeout) value += ", Strikeout";
    if (face) value += ", Face=" + std::to_string(face);
    if (!file.empty()) value += ", File=" + file;
    return value;
}

Font Font::parse(std::string_view text) {
    Font font;
    if (text.empty()) return font;
    font.size = coordinate(text);
    while (!text.empty()) {
        while (text.starts_with(' ')) text.remove_prefix(1);
        if (text.starts_with("File=")) {
            font.file = text.substr(5); // paths can contain commas
            break;
        }
        const auto flag = part(text);
        if (flag == "Bold") font.bold = true;
        else if (flag == "Italic") font.italic = true;
        else if (flag == "Underline") font.underline = true;
        else if (flag == "Strikeout") font.strikeout = true;
        else if (flag.starts_with("Face=")) {
            const auto last = flag.data() + flag.size();
            const auto result = std::from_chars(flag.data() + 5, last, font.face);
            if (result.ec != std::errc{} || result.ptr != last) throw ScriptError("Invalid font face index.");
        } else throw ScriptError("Expected Bold, Italic, Underline, Strikeout, Face= or File= after the font size.");
    }
    font.validate();
    return font;
}

std::string pointText(Point2D p) { return decimal(p.x) + ", " + decimal(p.y); }
bool hasGeometryLiteral(const TypeDesc* t) {
    return t && (t->cpp == typeid(Font) || t->cpp == typeid(Color) || t->cpp == typeid(Point2D) || t->cpp == typeid(Size2D) ||
                 t->cpp == typeid(Rect2D) || t->cpp == typeid(Pen) || t->cpp == typeid(Brush));
}

Value geometryLiteral(const Registry& reg, const TypeDesc* t, std::string_view text) {
    if (text.empty()) return reg.defaultValue(t);
    const auto wrap = [&](auto v) {
        if (!text.empty()) throw ScriptError("Unexpected extra components.");
        return reg.wrap(std::make_shared<decltype(v)>(v));
    };
    if (t->cpp == typeid(Font)) return reg.wrap(std::make_shared<Font>(Font::parse(text)));
    if (t->cpp == typeid(Point2D)) return wrap(Point2D{coordinate(text), coordinate(text)});
    if (t->cpp == typeid(Size2D)) return wrap(Size2D{coordinate(text), coordinate(text)});
    if (t->cpp == typeid(Rect2D)) return wrap(Rect2D{{coordinate(text), coordinate(text)}, {coordinate(text), coordinate(text)}});
    auto c = Color::parse(part(text));
    if (t->cpp == typeid(Color)) return wrap(c);
    if (c.themeIndex) throw ScriptError("Use Theme Color to resolve a palette index first.");
    if (t->cpp == typeid(Brush)) return wrap(Brush{c});
    if (t->cpp == typeid(Pen)) return wrap(makePen(c, text.empty() ? 2 : coordinate(text)));
    throw ScriptError("Unknown geometry type.");
}

bool canSplitPin(const TypeDesc* t) {
    return t && (hasGeometryLiteral(t) || (t->isStruct() && !t->fields.empty()));
}

std::string splitProperty(PinDir dir, const std::string& name) {
    return (dir == PinDir::In ? "split.in." : "split.out.") + name;
}

std::vector<Value> pinFields(const Registry& reg, const TypeDesc* type, const Value& value) {
    if (type->isStruct()) {
        auto object = reg.convert(value, type);
        return object.structPtr()->fields;
    }
    std::vector<Value> out;
    const auto* obj = value.objectPtr();
    for (const auto& field : type->properties)
        out.push_back(obj ? field.get(*obj) : reg.defaultValue(field.type));
    return out;
}

Value combinePinFields(const Registry& reg, const TypeDesc* type, const Value* v) {
    if (type->isStruct()) {
        auto out = reg.defaultValue(type);
        auto& fields = out.structPtr()->fields;
        for (std::size_t i = 0; i < fields.size(); ++i) fields[i] = v[i].deepCopy();
        return out;
    }
    const auto wrap = [&](auto value) { return reg.wrap(std::make_shared<decltype(value)>(value)); };
    if (type->cpp == typeid(Font)) {
        Font font{v[0].toFloat(), v[1].toBool(), v[2].toBool(), v[3].toBool(), v[4].toBool(), v[5].str(), v[6].toInt()};
        font.validate();
        return wrap(std::move(font));
    }
    if (type->cpp == typeid(Point2D)) return wrap(Point2D{v[0].toFloat(), v[1].toFloat()});
    if (type->cpp == typeid(Size2D)) return wrap(Size2D{v[0].toFloat(), v[1].toFloat()});
    if (type->cpp == typeid(Rect2D)) {
        const auto p = reg.unwrap<Point2D>(v[0]);
        const auto s = reg.unwrap<Size2D>(v[1]);
        return wrap(Rect2D{p ? *p : Point2D{}, s ? *s : Size2D{}});
    }
    if (type->cpp == typeid(Color)) {
        const auto channel = [&](int i) {
            const auto n = v[i].toInt();
            if (n < 0 || n > 255) throw ScriptError("Color channels must be between 0 and 255.");
            return std::uint8_t(n);
        };
        return wrap(Color{channel(0), channel(1), channel(2), channel(3)});
    }
    const auto c = reg.unwrap<Color>(v[0]);
    if (c && c->themeIndex) throw ScriptError("Resolve the theme color before drawing.");
    if (type->cpp == typeid(Pen)) return wrap(makePen(c ? *c : Pen{}.color, v[1].toFloat()));
    if (type->cpp == typeid(Brush)) return wrap(Brush{c ? *c : Brush{}.color});
    throw ScriptError("Unsupported split pin.");
}

static Color makeColorHSV(double hue, double saturation, double value, std::int64_t alpha) {
    if (!std::isfinite(hue)) throw ScriptError("Hue must be finite.");
    if (!(saturation >= 0 && saturation <= 100 && value >= 0 && value <= 100))
        throw ScriptError("Saturation and Value must be between 0 and 100 percent.");
    if (alpha < 0 || alpha > 255) throw ScriptError("Alpha must be between 0 and 255.");
    double degrees = std::fmod(hue, 360.);
    if (degrees < 0) degrees += 360.;
    const double sector = degrees / 60.;
    const double peak = value / 100.;
    const double chroma = peak * (saturation / 100.);
    const double middle = chroma * (1. - std::abs(std::fmod(sector, 2.) - 1.));
    const auto channel = [](double x) { return static_cast<std::uint8_t>(std::lround(x * 255.)); };
    const auto high = channel(peak), low = channel(peak - chroma), mid = channel(peak - chroma + middle);
    const auto a = static_cast<std::uint8_t>(alpha);
    switch (static_cast<int>(sector)) {
    case 1: return {mid, high, low, a};
    case 2: return {low, high, mid, a};
    case 3: return {low, mid, high, a};
    case 4: return {mid, low, high, a};
    case 5: return {high, low, mid, a};
    default: return {high, mid, low, a};
    }
}

void registerGraphicsTypes(Registry& r) {
    r.registerEnum<PixelFormat>("PixelFormat", "Graphics")
        .value("RGBA8", PixelFormat::RGBA8).value("BGRA8", PixelFormat::BGRA8)
        .value("RGB8", PixelFormat::RGB8).value("BGR8", PixelFormat::BGR8).value("Gray8", PixelFormat::Gray8);
    r.registerEnum<AlphaMode>("AlphaMode", "Graphics")
        .value("Straight", AlphaMode::Straight).value("Premultiplied", AlphaMode::Premultiplied).value("Opaque", AlphaMode::Opaque);
    r.registerClass<Point2D>("Point2D", "Graphics")
        .readonly("X", &Point2D::x).readonly("Y", &Point2D::y).toString(pointText);
    r.addFunction("Graphics.Make Point", [](double x, double y) {
        if (!std::isfinite(x) || !std::isfinite(y)) throw ScriptError("Point coordinates must be finite.");
        return Point2D{x, y};
    }, {"X", "Y"}).makePure().withCategory("Graphics|Point2D").withResultName("Point");
    r.registerClass<Font>("Font", "Graphics").toString([](const Font& f) { return f.text(); })
        .readonly("Size", &Font::size).readonly("Bold", &Font::bold).readonly("Italic", &Font::italic)
        .readonly("Underline", &Font::underline).readonly("Strikeout", &Font::strikeout)
        .readonly("Font File", [](const Font& font) { return font.file; }).readonly("Face", &Font::face);
    r.addFunction("Graphics.Make Font", [](double size, bool bold, bool italic, bool underline, bool strikeout,
                                          std::string file, std::int64_t face) {
        Font font{size, bold, italic, underline, strikeout, std::move(file), face};
        font.validate();
        return font;
    }, {"Size", "Bold", "Italic", "Underline", "Strikeout", "Font File", "Face"})
        .makePure().withCategory("Graphics|Font").withResultName("Font").withKeywords("typeface text style");
    r.registerClass<Color>("Color", "Graphics")
        .toString([](const Color& c) { return c.text(); })
        .readonly("Red", &Color::red).readonly("Green", &Color::green)
        .readonly("Blue", &Color::blue).readonly("Alpha", &Color::alpha);
    r.addFunction("Graphics.Make Color", [](std::int64_t red, std::int64_t green, std::int64_t blue, std::int64_t alpha) {
        for (auto component : {red, green, blue, alpha})
            if (component < 0 || component > 255) throw ScriptError("Color channels must be between 0 and 255.");
        return Color{std::uint8_t(red), std::uint8_t(green), std::uint8_t(blue), std::uint8_t(alpha)};
    }, {"Red", "Green", "Blue", "Alpha"}).makePure().withCategory("Graphics|Color").withDefault(3, Value(255)).withResultName("Color");
    r.addFunction("Graphics.Make Color HSV", makeColorHSV, {"Hue", "Saturation", "Value", "Alpha"})
        .makePure().withCategory("Graphics|Color").withResultName("Color")
        .withDefault(1, Value(100.)).withDefault(2, Value(100.)).withDefault(3, Value(255))
        .withKeywords("hsva hue saturation brightness")
        .withDoc("Hue wraps every 360 degrees. Saturation and Value are percentages (0-100). Alpha is 0-255.");
    r.registerClass<Size2D>("Size2D", "Graphics")
        .readonly("Width", &Size2D::width).readonly("Height", &Size2D::height).toString(sizeText);
    r.registerClass<Rect2D>("Rect2D", "Graphics")
        .readonly("Position", [](const Rect2D& rect) { return rect.position; })
        .readonly("Size", [](const Rect2D& rect) { return rect.size; })
        .toString([](const Rect2D& rect) { return pointText(rect.position) + ", " + sizeText(rect.size); });
    r.registerClass<Pen>("Pen", "Graphics")
        .readonly("Color", [](const Pen& p) { return p.color; }).readonly("Width", &Pen::width)
        .toString([](const Pen& p) { return p.color.text() + ", " + decimal(p.width); });
    r.registerClass<Brush>("Brush", "Graphics")
        .readonly("Color", [](const Brush& brush) { return brush.color; })
        .toString([](const Brush& brush) { return brush.color.text(); });
    r.addFunction("Graphics.Make Size", [](double w, double h) { return Size2D{w, h}; }, {"Width", "Height"})
        .makePure().withCategory("Graphics|Size2D").withResultName("Size");
    r.addFunction("Graphics.Make Rect", [](Point2D p, Size2D size) { return Rect2D{p, size}; }, {"Position", "Size"})
        .makePure().withCategory("Graphics|Rect2D").withResultName("Bounds").withDefault(0, Value("0, 0")).withDefault(1, Value("100, 60"));
    r.addFunction("Graphics.Make Rect From Center", [](Point2D center, double rx, double ry) {
        return Rect2D{{center.x - rx, center.y - ry}, {2 * rx, 2 * ry}};
    }, {"Center", "Radius X", "Radius Y"}).makePure().withCategory("Graphics|Rect2D").withResultName("Bounds")
        .withDefault(0, Value("0, 0")).withDefault(1, Value(10.)).withDefault(2, Value(10.));
    r.addFunction("Graphics.Make Pen", makePen, {"Color", "Width"}).makePure().withCategory("Graphics|Pen")
        .withResultName("Pen").withDefault(0, Value("#2385D9")).withDefault(1, Value(2.));
    r.addFunction("Graphics.Make Brush", [](Color color) {
        if (color.themeIndex) throw ScriptError("Resolve the theme color before drawing.");
        return Brush{color};
    }, {"Color"})
        .makePure().withCategory("Graphics|Brush").withResultName("Brush").withDefault(0, Value("#2385D9"));
    r.registerClass<Image>("Image", "Graphics")
        .doc("An image of decoded pixels. Duplicate Image captures its current pixels.")
        .toString([](const Image& image) {
            return "Image (" + std::to_string(image.width()) + " x " + std::to_string(image.height()) + ")";
        })
        .method("Get Width", &Image::width)
        .method("Get Height", &Image::height)
        .method("Get Pixel Format", &Image::format)
        .method("Get Alpha Mode", &Image::alphaMode)
        .method("Get Pixel Byte Count", &Image::byteCount);
    auto info = builtins::pureNode("graphics.image.info", "Get Image Info", "Graphics|Image");
    info.pins = {reads(dataIn("Target", "Image")), dataOut("Width", "int"), dataOut("Height", "int"),
                 advanced(dataOut("Pixel Format", "PixelFormat")), advanced(dataOut("Alpha Mode", "AlphaMode")),
                 advanced(dataOut("Pixel Byte Count", "int"))};
    for (const auto& pin : info.pins) {
        if (pin.dir != PinDir::Out) continue;
        info.keywords += " Get " + pin.name;
        r.mutableFunction("Image.Get " + pin.name)->deprecation = {"0.9.0", "Use Get Image Info and its " + pin.name + " output."};
    }
    info.run = [](NodeCtx& c) {
        const auto image = c.registry().unwrap<Image>(c.in(0));
        if (!image) c.error("null object reference");
        c.out(0, image->width());
        c.out(1, image->height());
        c.out(2, std::int64_t(image->format()));
        c.out(3, std::int64_t(image->alphaMode()));
        c.out(4, image->byteCount());
    };
    r.addNode(std::move(info));
    r.registerClass<Painter>("Painter", "Graphics").abstract()
        .method("Get Shape Count", &Painter::count)
        .method("Clear", &Painter::clear)
        .method("Remove Shape", &Painter::remove, {"Key"});
}

} // namespace fg
