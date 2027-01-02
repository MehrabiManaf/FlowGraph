// SPDX-License-Identifier: MIT
#include "Graphics.hpp"
#include "FileIo.hpp"
#include <SheenBidi/SheenBidi.h>
#include <hb.h>
#include <hb-ot.h>
#include <thorvg.h>
#include <cmath>
#include <limits>

namespace graphics {
#ifdef FG_DRAWING_FONT
extern const unsigned char drawingFont[];
extern const std::size_t drawingFontSize;
#endif

namespace {
template<auto Release, class T> auto own(T* p) {
    if (!p) throw ScriptError("Could not prepare the text layout.");
    return std::unique_ptr<T, decltype(Release)>(p, Release);
}

hb_blob_t* loadFont(const std::string& file) {
    if (file.empty()) {
#ifdef FG_DRAWING_FONT
        return hb_blob_create(reinterpret_cast<const char*>(drawingFont), static_cast<unsigned>(drawingFontSize),
                              HB_MEMORY_MODE_READONLY, nullptr, nullptr);
#else
        // Minimal checkouts without the GLWidgets submodule.
        for (const char* path : {
#ifdef _WIN32
                 "C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf"
#elif defined(__APPLE__)
                 "/System/Library/Fonts/Supplemental/Arial.ttf", "/System/Library/Fonts/Helvetica.ttc"
#else
                 "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/dejavu/DejaVuSans.ttf",
                 "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
                 "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf"
#endif
             })
            if (auto* blob = hb_blob_create_from_file_or_fail(path)) return blob;
        throw ScriptError("No default font available. Specify Font File.");
#endif
    }
    std::ifstream input(file::path(file), std::ios::binary | std::ios::ate);
    const auto length = input.tellg();
    if (length <= 0 || length > 128 * 1024 * 1024) throw ScriptError("Invalid font file: " + file);
    std::string bytes(static_cast<std::size_t>(length), '\0');
    if (!input.seekg(0).read(bytes.data(), length)) throw ScriptError("Could not read font: " + file);
    return hb_blob_create(bytes.data(), static_cast<unsigned>(bytes.size()), HB_MEMORY_MODE_DUPLICATE, nullptr, nullptr);
}

auto loadFace(const std::string& file, std::int64_t index) {
    auto blob = own<hb_blob_destroy>(loadFont(file));
    if (index < 0 || index >= hb_face_count(blob.get())) throw ScriptError("Invalid font or face index.");
    auto face = own<hb_face_destroy>(hb_face_create(blob.get(), static_cast<unsigned>(index)));
    if (hb_face_get_glyph_count(face.get()) == 0) throw ScriptError("The font has no glyphs.");
    hb_face_make_immutable(face.get());
    return face;
}

auto fontFace(const std::string& file, std::int64_t index) {
#ifdef FG_DRAWING_FONT
    // Share only the immutable bundled font and its parsed tables. An external
    // file may change between calls, even if its path and face stay the same.
    if (file.empty() && index == 0) {
        static const auto bundled = loadFace({}, 0);
        return own<hb_face_destroy>(hb_face_reference(bundled.get()));
    }
#endif
    return loadFace(file, index);
}

struct Outline {
    tvg::Shape& shape;
    float x = 0, y = 0;
    bool ok = true;
    // HarfBuzz uses 26.6 coordinates with the positive Y axis pointing up.
    float px(float v) const { return x + v / 64; }
    float py(float v) const { return y - v / 64; }
    void check(tvg::Result result) { ok &= result == tvg::Result::Success; }
};

auto drawFunctions() {
    auto funcs = own<hb_draw_funcs_destroy>(hb_draw_funcs_create());
    hb_draw_funcs_set_move_to_func(funcs.get(), [](hb_draw_funcs_t*, void* data, hb_draw_state_t*, float x, float y, void*) {
        auto& o = *static_cast<Outline*>(data);
        o.check(o.shape.moveTo(o.px(x), o.py(y)));
    }, nullptr, nullptr);
    hb_draw_funcs_set_line_to_func(funcs.get(), [](hb_draw_funcs_t*, void* data, hb_draw_state_t*, float x, float y, void*) {
        auto& o = *static_cast<Outline*>(data);
        o.check(o.shape.lineTo(o.px(x), o.py(y)));
    }, nullptr, nullptr);
    hb_draw_funcs_set_cubic_to_func(funcs.get(), [](hb_draw_funcs_t*, void* data, hb_draw_state_t*, float a, float b, float c,
                                                    float d, float x, float y, void*) {
        auto& o = *static_cast<Outline*>(data);
        o.check(o.shape.cubicTo(o.px(a), o.py(b), o.px(c), o.py(d), o.px(x), o.py(y)));
    }, nullptr, nullptr);
    hb_draw_funcs_set_close_path_func(funcs.get(), [](hb_draw_funcs_t*, void* data, hb_draw_state_t*, void*) {
        auto& o = *static_cast<Outline*>(data);
        o.check(o.shape.close());
    }, nullptr, nullptr);
    hb_draw_funcs_make_immutable(funcs.get());
    return funcs;
}
} // namespace

// Called under the software renderer lock. Shape each directional run before
// extracting outlines, so joins, ligatures and combining marks survive rasterization.
void textOutline(tvg::Shape& shape, const Drawing::Text& command) {
    const auto& spec = command.font;
    const double size = spec.size > 0 ? spec.size : 16;
    const auto& text = command.content;
    const auto& file = spec.file;
    const auto index = spec.face;
    if (!std::isfinite(size) || size <= 0 || size > 4096 || text.size() > std::numeric_limits<int>::max())
        throw ScriptError("Invalid text length or font size.");
    static const auto funcs = drawFunctions();
    auto face = fontFace(file, index);
    auto font = own<hb_font_destroy>(hb_font_create(face.get()));
    hb_ot_font_set_funcs(font.get());
    if (spec.bold) hb_font_set_synthetic_bold(font.get(), 1.f / 32, 1.f / 32, true);
    if (spec.italic) hb_font_set_synthetic_slant(font.get(), .2f);
    const int scale = std::max(1, int(std::round(size * 64)));
    hb_font_set_scale(font.get(), scale, scale);
    hb_font_extents_t metrics{};
    hb_font_get_h_extents(font.get(), &metrics);
    float baseline = metrics.ascender / 64.f;
    const float height = std::max(float(size), (metrics.ascender - metrics.descender + metrics.line_gap) / 64.f);
    auto buffer = own<hb_buffer_destroy>(hb_buffer_create());
    Outline outline{shape};
    for (std::size_t pos = 0; pos < text.size();) {
        const auto end = text.find_first_of("\r\n", pos);
        const std::string_view line(text.data() + pos, (end == std::string::npos ? text.size() : end) - pos);
        if (!line.empty()) {
            const SBCodepointSequence sequence{SBStringEncodingUTF8, line.data(), line.size()};
            auto algorithm = own<SBAlgorithmRelease>(SBAlgorithmCreate(&sequence));
            auto para = own<SBParagraphRelease>(SBAlgorithmCreateParagraph(algorithm.get(), 0, line.size(), SBLevelDefaultLTR));
            auto visual = own<SBLineRelease>(SBParagraphCreateLine(para.get(), 0, line.size()));
            const auto* runs = SBLineGetRunsPtr(visual.get());
            float pen = 0;
            for (SBUInteger i = 0; i < SBLineGetRunCount(visual.get()); ++i) {
                const auto& run = runs[i];
                auto* b = buffer.get();
                hb_buffer_reset(b);
                hb_buffer_add_utf8(b, line.data(), int(line.size()), unsigned(run.offset), int(run.length));
                hb_buffer_set_direction(b, run.level & 1 ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
                hb_buffer_guess_segment_properties(b);
                hb_shape(font.get(), b, nullptr, 0);
                unsigned count = 0;
                const auto* infos = hb_buffer_get_glyph_infos(b, &count);
                const auto* offsets = hb_buffer_get_glyph_positions(b, nullptr);
                for (unsigned g = 0; g < count; ++g) {
                    outline.x = command.x + pen + offsets[g].x_offset / 64.f;
                    outline.y = command.y + baseline - offsets[g].y_offset / 64.f;
                    hb_font_draw_glyph(font.get(), infos[g].codepoint, funcs.get(), &outline);
                    pen += offsets[g].x_advance / 64.f;
                    if (!outline.ok || pen > 65535) throw ScriptError("Text exceeds the drawing limits.");
                }
            }
            const auto mark = [&](float offset) {
                if (pen > 0 && shape.appendRect(command.x, command.y + baseline + offset, pen,
                                               std::max(1.f, float(size) / 16), 0, 0) != tvg::Result::Success)
                    throw ScriptError("Could not draw text decoration.");
            };
            if (spec.underline) mark(float(size) * .24f);
            if (spec.strikeout) mark(float(size) * -.3f);
        }
        if (end == std::string::npos) break;
        pos = end + 1;
        if (text[end] == '\r' && pos < text.size() && text[pos] == '\n') ++pos;
        baseline += height;
        if (baseline > 65535) throw ScriptError("Text exceeds the drawing limits.");
    }
}
} // namespace graphics
