// SPDX-License-Identifier: GPL-3.0-only
#include "TutorialSamples.hpp"
#include "TutorialDocuments.hpp"
#include "FileIo.hpp"

#include <FlowGraph/Json.hpp>
#include <GLWidgets/Widgets/ComboBox.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <algorithm>
#include <filesystem>
#include <stdexcept>

namespace flowstudio {
namespace {
using glw::tr;
constexpr std::string_view counterControls[]{"CountLabel", "CountButton"};
constexpr std::string_view ticketControls[]{"TotalLabel"};
constexpr std::string_view waveControls[]{"WaveChart"};

constexpr TutorialSample samples[]{
    {ProjectType::Script, "DiceRoller.flow", "Dice Roller", "Roll a virtual die with as many sides as you like.",
     documents::DiceRoller, {}},
    {ProjectType::Script, "GemVault.flow", "Gem Vault", "Store rubies in a Map, calculate their gold value and inspect a key in Watch.",
     documents::GemVault, {}},
    {ProjectType::Form, "ClickCounter.flowui", "Click Counter", "Build a button that keeps count and updates a label.",
     documents::ClickCounter, counterControls, "Count a click",
     "Select CountButton in Inspector. In Details, use Edit Logic next to Clicked.",
     "Click 'Count a click' in the Preview window. The label should change to 'Clicks: 1'.",
     "Click 'Count a click' in Preview again to stop at the breakpoint."},
    {ProjectType::Form, "TicketBooth.flowui", "Ticket Booth", "Compare horizontal and vertical layouts and calculate the ticket total.",
     documents::TicketBooth, ticketControls, "Tickets",
     "Select 'Tickets' in Inspector. In Details, use Edit Logic next to Value Changed.",
     "Change the quantity in Preview and watch the total update.",
     "Change the quantity in Preview again to stop at the breakpoint.", true},
    {ProjectType::Form, "WaveMonitor.flowui", "Wave Monitor", "Draw a live waveform with a timer and a line chart.",
     documents::WaveMonitor, waveControls, nullptr,
     "Select Root Layout in Inspector. In Details, find the Sample timer and use Edit Logic next to Timeout.",
     "Watch the chart in Preview. The Sample timer adds a point to the Wave series every 200 ms.",
     "Wait for the next timer tick to stop at the breakpoint."},
};

// A popup keeps the size it had when opened. Measure every translation at the
// same wrap width so changing the selection never borrows space from the footer.
class SampleDescriptions final : public glw::Widget {
public:
    void select(std::size_t index) {
        for (std::size_t i = 0; i < children().size(); ++i)
            children()[i]->setVisible(i == index);
    }

private:
    glw::Size measureContent(glw::Size available) override {
        glw::Size result{};
        for (const auto& child : children()) {
            const auto size = child->measureEvenHidden(available);
            result.width = std::max(result.width, size.width);
            result.height = std::max(result.height, size.height);
        }
        return result;
    }
};

std::string practiceDocument(const TutorialSample& sample) {
    auto document = fg::Json::parse(std::string(sample.document));
    auto& script = sample.type == ProjectType::Form ? document["logic"] : document;
    script.set("variables", fg::Json::array());
    auto& graphs = script["graphs"].items();
    if (sample.type == ProjectType::Form) {
        graphs.clear();
        std::erase_if(document["layout"]["items"].items(), [&](const fg::Json& item) {
            return std::ranges::find(sample.buildControls, item["id"].asString()) != sample.buildControls.end();
        });
        return document.dump() + '\n';
    }
    std::erase_if(graphs, [](const fg::Json& graph) { return graph["kind"].asString() != "event"; });
    for (auto& graph : graphs) {
        std::erase_if(graph["nodes"].items(), [](const fg::Json& node) {
            return !node["def"].asString().starts_with("event:");
        });
        graph.set("connections", fg::Json::array());
    }
    return document.dump() + '\n';
}
}

void chooseTutorialSample(glw::Widget& owner, bool formsAvailable,
                          std::function<void(const TutorialSample&, bool)> open) {
    if (!owner.root()) return;
    const auto& translator = owner.root()->context().translator;
    std::vector<glw::LocalizedText> names;
    std::vector<const TutorialSample*> choices;
    for (const auto& sample : samples) {
        if (!formsAvailable && sample.type == ProjectType::Form) continue;
        const auto type = sample.type == ProjectType::Form ? tr("FlowGUI Form") : tr("Flow Script");
        names.push_back(tr("{sample} ({type})").arg("sample", translator.resolve(tr(sample.title)))
                                              .arg("type", translator.resolve(type)));
        choices.push_back(&sample);
    }
    auto content = std::make_unique<glw::Widget>();
    content->setMinimumSize({340, 0});
    content->setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical, 8.0f));
    auto& picker = content->add(std::make_unique<glw::ComboBox>(glw::ComboBox::Props{.items = std::move(names)}));
    auto& descriptions = content->add(std::make_unique<SampleDescriptions>());
    for (const auto* sample : choices) {
        auto& label = descriptions.add(std::make_unique<glw::Label>(
            glw::Label::Props{.text = tr(sample->description), .wrap = true}));
        label.setAlignment(glw::Alignment::Stretch, glw::Alignment::Start);
    }
    descriptions.select(0);
    content->add(std::make_unique<glw::Label>(glw::Label::Props{
        .text = tr("Practice advances when you complete each task. Open Solution to see the completed project."),
        .muted = true, .wrap = true}));
    // Keep the selected index independent of the dialog's widgets.
    auto selected = std::make_shared<std::size_t>(0);
    picker.setOnChanged([&descriptions, selected](std::size_t index) {
        *selected = index;
        descriptions.select(index);
    });
    glw::showDialog(owner, {.title = tr("Tutorial Samples"), .content = std::move(content),
        .buttons = {tr("Start Practice"), tr("Open Solution"), tr("Cancel")},
        .onClosed = [choices = std::move(choices), selected, open = std::move(open)](auto button) {
            if (button && *button < 2) open(*choices.at(*selected), *button == 0);
        }});
}

std::string createTutorialCopy(const TutorialSample& sample, bool practice, const std::string& preferencesFolder) {
    namespace fs = std::filesystem;
    if (preferencesFolder.empty()) throw std::runtime_error("Could not locate the FlowStudio preferences folder.");
    const auto root = fg::file::path(preferencesFolder) / "Tutorials";
    fs::create_directories(root);
    const fs::path file = sample.file;
    const auto stem = file.stem().string() + (practice ? "" : "-Solution");
    auto directory = root / stem;
    for (std::size_t attempt = 2; !fs::create_directory(directory); ++attempt)
        directory = root / (stem + "-" + std::to_string(attempt));
    const auto path = fg::file::utf8(directory / file);
    try {
        fg::file::replace(path, practice ? practiceDocument(sample) : std::string(sample.document));
    } catch (...) {
        std::error_code ignored;
        fs::remove(directory, ignored);
        throw;
    }
    return path;
}

}
