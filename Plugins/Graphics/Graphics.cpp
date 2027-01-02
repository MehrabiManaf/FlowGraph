// SPDX-License-Identifier: MIT
#include "Graphics.hpp"
#include <FlowGraph/Plugin.hpp>
#include <FlowGraph/AdvancedPins.hpp>
#include <algorithm>
#include <numbers>
#include <cmath>

namespace graphics {
namespace {
using ColorInput = std::shared_ptr<const Color>;

Color color(const ColorInput& value, Color fallback) {
    if (!value) return fallback;
    if (value->themeIndex) throw ScriptError("Use Theme Color to resolve the palette before drawing.");
    return *value;
}

constexpr Color transparent{0, 0, 0, 0};

float number(double value) {
    if (!std::isfinite(value) || std::abs(value) > 1e8) throw ScriptError("Invalid drawing coordinate.");
    return static_cast<float>(value);
}

void operation(Registry& reg, std::string id, std::string name, std::string doc,
               std::vector<PinDef> inputs, std::vector<PinDef> outputs, std::function<void(NodeCtx&)> run) {
    NodeDef def;
    def.id = "graphics." + id;
    def.title = std::move(name);
    def.category = "Graphics|Image";
    def.doc = std::move(doc);
    def.pins.push_back(execIn());
    for (auto& pin : inputs) def.pins.push_back(std::move(pin));
    def.pins.push_back(execOut());
    def.pins.push_back(execOut("Failed"));
    for (auto& pin : outputs) def.pins.push_back(std::move(pin));
    def.pins.push_back(dataOut("Error", "string"));
    def.run = [run = std::move(run), count = outputs.size()](NodeCtx& c) {
        try {
            run(c);
            c.out(count, Value(std::string{}));
            c.next(0);
        } catch (const AbortError&) {
            throw;
        } catch (const std::exception& e) {
            for (std::size_t i = 0; i < count; ++i) c.out(i, Value{});
            c.out(count, Value(std::string(e.what())));
            c.next(1);
        }
    };
    reg.addNode(std::move(def));
}

const Image& inputImage(NodeCtx& c) {
    auto image = c.registry().unwrap<Image>(c.in(0));
    if (!image) throw ScriptError("Missing image.");
    return *image; // the input pin retains the object for this call
}

// The image is kept alive through commit. Nothing is written to it until
// the complete command list has rendered successfully.
class ImagePainter final : public Painter {
public:
    explicit ImagePainter(Image& image) : target_(image.shared_from_this()), revision_(image.revision()) {
        setBackground(image.snapshot());
    }
    Picture end() {
        const auto marks = snapshot();
        if (target_->revision() != revision_)
            throw ScriptError("This image has changed since Begin Drawing.");
        if (marks.count() != 0) {
            const auto rendered = render(marks, target_->width(), target_->height(), transparent, marks.background().get());
            target_->replacePixels(*rendered);
        }
        finish();
        return std::move(target_);
    }
private:
    Picture target_;
    std::uint64_t revision_;
};

void registerImages(Registry& reg) {
    auto target = dataIn("Target", "Image");
    target.access = PinAccess::Read;
    const auto quality = dataIn("Quality", "int", Value(90));
    operation(reg, "load", "Load Image", "Read a PNG, JPEG or SVG file.", {dataIn("Path", "string")},
        {dataOut("Image", "Image")}, [](NodeCtx& c) { c.out(0, c.registry().wrap(load(c.in(0).str()))); });
    operation(reg, "decode", "Decode Image", "Decode PNG, JPEG or SVG file contents.", {dataIn("Bytes", "bytes")},
        {dataOut("Image", "Image")}, [](NodeCtx& c) { c.out(0, c.registry().wrap(decode(c.in(0).bytes()))); });
    operation(reg, "save", "Save Image", "Save as PNG or JPEG by extension. JPEG flattens transparency on white.",
        {target, dataIn("Path", "string"), quality}, {}, [](NodeCtx& c) {
            save(inputImage(c), c.in(1).str(), c.in(2).toInt());
        });
    operation(reg, "encode", "Encode Image", "Encode PNG or JPEG file contents.",
        {target, dataIn("Format", "string", Value("PNG")), quality}, {dataOut("Bytes", "bytes")}, [](NodeCtx& c) {
            c.out(0, Value(encode(inputImage(c), c.in(1).str(), c.in(2).toInt())));
        });
    operation(reg, "pixels", "Image From Pixels", "Raw rows. A zero stride means tightly packed. Negative strides start at the last row.",
        {dataIn("Pixels", "bytes"), dataIn("Width", "int"), dataIn("Height", "int"), dataIn("Format", "PixelFormat"),
         dataIn("Row Stride", "int")}, {dataOut("Image", "Image")}, [](NodeCtx& c) {
            const auto h = c.in(2).toInt(), stride = c.in(4).toInt();
            auto data = c.in(0).bytes();
            std::size_t offset = 0;
            if (stride < 0) {
                const auto step = std::uint64_t(0) - std::uint64_t(stride);
                if (h <= 0 || std::uint64_t(h - 1) > data.size() / step) throw ScriptError("Invalid row stride.");
                offset = std::size_t((h - 1) * step);
            }
            c.out(0, c.registry().wrap(Image::create(c.in(1).toInt(), h, PixelFormat(c.in(3).toInt()),
                                                      {std::move(data), offset, stride})));
        });
    reg.addFunction("Graphics.Create Image", [](std::int64_t w, std::int64_t h, ColorInput background) {
        const auto count = pixelCount(w, h);
        const auto c = color(background, transparent);
        std::string pixels(count * 4, '\0');
        for (std::size_t i = 0; i < pixels.size(); i += 4) {
            pixels[i] = char(c.red); pixels[i + 1] = char(c.green);
            pixels[i + 2] = char(c.blue); pixels[i + 3] = char(c.alpha);
        }
        return Image::create(w, h, PixelFormat::RGBA8, {Bytes(std::move(pixels))});
    }, {"Width", "Height", "Background"}).withCategory("Graphics|Image").withResultName("Image")
        .withDefault(0, Value(640)).withDefault(1, Value(480));
    reg.addExtension("Get Pixels", [](const Image& image, PixelFormat format) {
        return image.pixels(format);
    }, {"Format"}).withResultName("Pixels").withDoc("Tightly packed rows from top to bottom with straight alpha.");
    reg.addExtension("Convert Pixel Format", [](const Image& image, PixelFormat format) {
        return Image::create(image.width(), image.height(), format, {image.pixels(format)});
    }, {"Format"}).withResultName("Image");
    reg.registerClass<ImagePainter>("ImagePainter", "Graphics").base<Painter>();
    reg.addExtension("Duplicate Image", [](const Image& image) { return image.snapshot(); }).withResultName("Image");
    reg.addExtension("Begin Drawing", [](Image& image) { return std::make_shared<ImagePainter>(image); })
        .withResultName("Painter").withDoc("Record keyed shapes for this image. End Drawing applies them together.");
    reg.addExtension("End Drawing", [](ImagePainter& painter) { return painter.end(); })
        .withResultName("Image").withDoc("Apply all pending shapes to the target image once and close the painter.");
}

void registerDrawing(Registry& reg) {
    reg.addExtension("Set Transform", [](Painter& p, Point2D translation, double degrees, Point2D scale,
                                           Point2D pivot, bool combine) {
        if (!std::isfinite(degrees)) throw ScriptError("Invalid rotation.");
        const double a = std::remainder(degrees, 360.) * std::numbers::pi / 180.;
        const double c = std::cos(a), s = std::sin(a);
        const double xx = c*scale.x, xy = -s*scale.y, yx = s*scale.x, yy = c*scale.y;
        p.setTransform({number(xx), number(xy), number(translation.x + pivot.x - xx*pivot.x - xy*pivot.y),
                        number(yx), number(yy), number(translation.y + pivot.y - yx*pivot.x - yy*pivot.y)}, combine);
    }, {"Translation", "Rotation", "Scale", "Pivot", "Combine"})
        .withDefault(0, Value("0, 0")).withDefault(1, 0.).withDefault(2, Value("1, 1"))
        .withDefault(3, Value("0, 0")).withDefault(4, false)
        .withDoc("Scale then rotate clockwise in degrees around Pivot, then translate. Combine applies this in the current local space. Only subsequent shapes change.");
    reg.addExtension("Reset Transform", [](Painter& p) { p.setTransform({}); })
        .withDoc("Draw subsequent shapes in the original coordinates.");
    const auto outline = [](Pen pen) {
        if (pen.color.themeIndex) throw ScriptError("Resolve the theme color before drawing.");
        return pen;
    };
    reg.addExtension("Draw Line", [outline](Painter& p, Point2D a, Point2D b, Pen pen, std::string key) {
        p.draw(std::move(key), Drawing::Line{number(a.x), number(a.y), number(b.x), number(b.y), outline(pen)});
    }, {"Start", "End", "Pen", "Key"}).withDefault(0, Value("0, 0")).withDefault(1, Value("100, 100"))
        .withDefault(2, Value("#2385D9, 2"));
    reg.addExtension("Draw Path", [outline](Painter& p, std::vector<Point2D> points, Pen pen, bool closed,
                                             Brush brush, std::string key) {
        p.draw(std::move(key), Drawing::Path{std::move(points), outline(pen), closed ? brush : Brush{transparent}, closed});
    }, {"Points", "Pen", "Closed", "Brush", "Key"}).withDefault(1, Value("#2385D9, 2"))
        .withDefault(2, false).withDefault(3, Value("#00000000"))
        .withDoc("Join points with a pen. Enable Closed to connect the last point to the first and fill with Brush.");
    reg.addExtension("Draw Polyline", [outline](Painter& p, std::vector<Point2D> points, Pen pen, std::string key) {
        p.draw(std::move(key), Drawing::Path{std::move(points), outline(pen), {transparent}, false});
    }, {"Points", "Pen", "Key"}).withDefault(1, Value("#2385D9, 2"));
    reg.addExtension("Draw Polygon", [outline](Painter& p, std::vector<Point2D> points, Pen pen, Brush brush, std::string key) {
        p.draw(std::move(key), Drawing::Path{std::move(points), outline(pen), brush, true});
    }, {"Points", "Pen", "Brush", "Key"}).withDefault(1, Value("#000000, 0")).withDefault(2, Value("#2385D9"));
    reg.addExtension("Draw Rectangle", [outline](Painter& p, Rect2D r, Pen pen, Brush brush, double radius, std::string key) {
        p.draw(std::move(key), Drawing::Box{number(r.position.x), number(r.position.y), number(r.size.width),
            number(r.size.height), number(radius), brush, outline(pen)});
    }, {"Bounds", "Pen", "Brush", "Radius", "Key"}).withDefault(0, Value("0, 0, 100, 60"))
        .withDefault(1, Value("#000000, 0")).withDefault(2, Value("#2385D9"));
    reg.addExtension("Draw Ellipse", [outline](Painter& p, Rect2D r, Pen pen, Brush brush, std::string key,
                                              double start, double sweep, bool open) {
        const float rx = number(r.size.width) / 2, ry = number(r.size.height) / 2;
        const float cx = number(r.position.x) + rx, cy = number(r.position.y) + ry;
        if (rx < 0 || ry < 0 || !std::isfinite(start) || !std::isfinite(sweep))
            throw ScriptError("Invalid ellipse bounds or angles.");
        pen = outline(pen);
        if (open) {
            // The regular ellipse defaults to fill only. Give an open arc the brush color in that case.
            if (pen.width == 0) pen = {brush.color, 2};
            brush = {transparent};
        }
        if (std::abs(sweep) >= 360) {
            p.draw(std::move(key), Drawing::Ellipse{cx, cy, rx, ry, brush, pen});
            return;
        }
        if (sweep == 0 || rx == 0 || ry == 0) {
            if (!key.empty()) p.remove(key);
            return;
        }
        // Start at the center for a sector. Its triangle fan then covers even reflex angles without overlaps.
        constexpr double radians = std::numbers::pi / 180;
        start = std::remainder(start, 360.) * radians;
        sweep *= radians;
        const double radius = std::max(rx, ry);
        const int segments = std::clamp(int(std::ceil(std::abs(sweep) * std::sqrt(radius))), 2, 4096);
        std::vector<Point2D> points;
        points.reserve(segments + 2);
        if (!open) points.push_back({cx, cy});
        for (int i = 0; i <= segments; ++i) {
            const double angle = start + sweep * i / segments;
            points.push_back({cx + rx * std::cos(angle), cy + ry * std::sin(angle)});
        }
        p.draw(std::move(key), Drawing::Path{std::move(points), pen, brush, !open});
    }, {"Bounds", "Pen", "Brush", "Key", "Start Angle", "Sweep Angle", "Open Arc"}).withDefault(0, Value("0, 0, 60, 60"))
        .withDefault(1, Value("#000000, 0")).withDefault(2, Value("#2385D9")).withDefault(5, Value(360.))
        .withKeywords("circle arc pie sector wedge");
    reg.addExtension("Draw Text", [](Painter& p, std::string text, Point2D position, Font font, ColorInput ink, std::string key) {
        if (text.empty()) {
            if (!key.empty()) p.remove(key);
            return;
        }
        font.validate();
        p.draw(std::move(key), Drawing::Text{number(position.x), number(position.y), std::move(text),
                                            std::move(font), color(ink, {0, 0, 0})});
    }, {"Text", "Position", "Font", "Color", "Key"})
        .withDefault(1, Value("0, 0")).withDefault(2, Value("16")).withKeywords("draw string label caption");
    reg.addExtension("Draw Image", [](Painter& p, Picture image, Rect2D r, std::string key) {
        if (!image) throw ScriptError("Draw Image needs an image.");
        const auto w = r.size.width == 0 ? float(image->width()) : number(r.size.width);
        const auto h = r.size.height == 0 ? float(image->height()) : number(r.size.height);
        p.draw(std::move(key), Drawing::Picture{number(r.position.x), number(r.position.y), w, h, image->snapshot()});
    }, {"Image", "Destination", "Key"}).withDefault(1, Value("0, 0, 0, 0"));
    reg.addExtension("Export SVG", [](const Painter& p, Size2D size) {
        const auto d = p.snapshot();
        if (d.background() && size.width == 0 && size.height == 0)
            return exportSvg(d, d.background()->width(), d.background()->height());
        return exportSvg(d, int(number(size.width)), int(number(size.height)));
    }, {"Size"}).withDefault(0, Value("640, 480")).withResultName("SVG");
    reg.addExtension("Snapshot", [](const Painter& p, Size2D size) {
        const auto d = p.snapshot();
        if (d.background() && size.width == 0 && size.height == 0)
            return render(d, d.background()->width(), d.background()->height(), transparent, d.background().get());
        const int w = int(number(size.width)), h = int(number(size.height));
        pixelCount(w, h);
        return render(d, w, h, transparent, d.background().get());
    }, {"Size"}).withDefault(0, Value("640, 480")).withResultName("Image");
}
} // namespace
} // namespace graphics

FG_PLUGIN(reg) {
    graphics::registerImages(reg);
    graphics::registerDrawing(reg);
    for (const auto* name : {"Draw Polyline", "Draw Polygon"})
        reg.mutableFunction(std::string("Graphics.Painter.") + name)->deprecation =
            {"0.9.0", "Use Draw Path and choose Closed for a polygon."};
    fg::advancedInputs(reg, "graphics.pixels", {"Row Stride"});
    fg::advancedInputs(reg, "m:Graphics.Painter.Set Transform", {"Pivot", "Combine"});
    fg::advancedInputs(reg, "m:Graphics.Painter.Draw Path", {"Key", "Brush"});
    for (const char* id : {"graphics.save", "graphics.encode"}) fg::advancedInputs(reg, id, {"Quality"});
    for (const char* shape : {"Line", "Polyline", "Polygon", "Rectangle", "Ellipse", "Text", "Image"})
        fg::advancedInputs(reg, std::string("m:Graphics.Painter.Draw ") + shape, {"Key"});
    fg::advancedInputs(reg, "m:Graphics.Painter.Draw Rectangle", {"Radius"});
    fg::advancedInputs(reg, "m:Graphics.Painter.Draw Ellipse", {"Start Angle", "Sweep Angle", "Open Arc"});
}
