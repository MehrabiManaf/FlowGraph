// SPDX-License-Identifier: MIT
// Built against Core only. No knowledge of the producer's codec or backend.
#include <FlowGraph/Plugin.hpp>
#include <FlowGraph/SharedTypes/Image.hpp>

FG_PLUGIN(reg) {
    reg.addFunction("Probe.Test Image", [] {
        return fg::Image::create(80, 20, fg::PixelFormat::Gray8, {fg::Bytes(std::string(80 * 20, 'x'))});
    }).withResultName("Image");
    reg.addExtension("First Red", [](const fg::Image& image) {
        return int(image.pixels(fg::PixelFormat::RGBA8)[0]);
    }).makePure();
}
