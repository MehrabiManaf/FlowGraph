// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraph/Drawing.hpp>
#include <FlowGraph/Registry.hpp>

namespace fg {

// Canvas uses these same signatures and validates shapes on the script thread.
// The receiver decides whether to store them here or post them to the UI.
template<class Target, class Submit>
void bindDrawingCommands(ClassBuilder<Target>& methods, Submit submit) {
    using Shape = Drawing::Shape;
    methods.method("Draw Rectangle", [submit](Target& target, std::string key, double x, double y, double w, double h, std::string color) {
        submit(target, std::move(key), Shape::rectangle(x, y, w, h, color));
    }, {"Key", "X", "Y", "Width", "Height", "Color"});
    methods.method("Draw Circle", [submit](Target& target, std::string key, double x, double y, double radius, std::string color) {
        submit(target, std::move(key), Shape::circle(x, y, radius, color));
    }, {"Key", "X", "Y", "Radius", "Color"});
    methods.method("Draw Line", [submit](Target& target, std::string key, double x1, double y1, double x2, double y2, std::string color) {
        submit(target, std::move(key), Shape::line(x1, y1, x2, y2, color));
    }, {"Key", "X1", "Y1", "X2", "Y2", "Color"});
    methods.method("Draw Image", [submit](Target& target, std::string key, std::shared_ptr<Image> image, double x, double y, double w, double h) {
        submit(target, std::move(key), Shape::picture(x, y, w, h, std::move(image)));
    }, {"Key", "Image", "X", "Y", "Width", "Height"});
}

} // namespace fg
