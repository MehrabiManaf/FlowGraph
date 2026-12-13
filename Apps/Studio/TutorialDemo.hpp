// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Tutorials.hpp"
#include <GLWidgets/Widgets/Animation.hpp>
#include <GLWidgets/Widgets/Widget.hpp>

namespace flowstudio {

// A self-contained illustration. It never sends input to the actual editor.
class TutorialDemo final : public glw::Widget {
public:
    explicit TutorialDemo(Tutorials::Demo demo);
    void replay();
private:
    void onRootChanged() override;
    void paint(glw::PaintContext&) override;
    Tutorials::Demo demo_;
    glw::Animation progress_{[this] { invalidatePaint(); }};
};

}
