// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ProjectBrowser.hpp"
#include "Tutorials.hpp"
#include <span>

namespace glw { class Widget; }
namespace fged::gl { class Studio; }
namespace flowgui { struct Form; }

namespace flowstudio {

struct TutorialSample {
    ProjectType type;
    const char* file;
    const char* title;
    const char* description;
    std::string_view document;
    std::span<const std::string_view> buildControls;
    const char* previewControl = nullptr;
    const char* openEvent = nullptr;
    const char* tryPreview = nullptr;
    const char* triggerBreak = nullptr;
    bool compareLayouts = false;
};

void chooseTutorialSample(glw::Widget& owner, bool formsAvailable,
                          std::function<void(const TutorialSample&, bool practice)> open);
std::string createTutorialCopy(const TutorialSample& sample, bool practice, const std::string& preferencesFolder);
std::vector<Tutorials::PracticeStep> makeIntroduction(glw::Application&, fged::gl::Studio&, const flowgui::Form*);
std::vector<Tutorials::PracticeStep> makePractice(const TutorialSample& sample, fged::gl::Studio& editor,
                                                const flowgui::Form* form);

}
