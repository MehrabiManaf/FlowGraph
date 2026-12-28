// SPDX-License-Identifier: GPL-3.0-only
#include "ProjectBrowser.hpp"
#include "ExtensionManager.hpp"
#include "ExampleDocuments.hpp"
#include "FileIo.hpp"
#include "ProjectCopy.hpp"

#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Application.hpp>
#include <GLWidgets/Widgets/Button.hpp>
#include <GLWidgets/Widgets/ComboBox.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/ListView.hpp>
#include <GLWidgets/Widgets/Panel.hpp>
#include <GLWidgets/Widgets/ScrollArea.hpp>
#include <GLWidgets/Widgets/TabView.hpp>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <optional>
#include <utility>
#include <vector>

namespace flowstudio {
namespace {
using glw::tr;
constexpr std::size_t recentLimit = 10;

void stack(glw::Widget& widget, glw::Orientation direction, float gap) {
    widget.setLayout(std::make_unique<glw::StackLayout>(direction, gap));
}

enum class Glyph { Terminal, Form, Folder };

Glyph projectGlyph(ProjectType type) {
    return type == ProjectType::Form ? Glyph::Form : Glyph::Terminal;
}

class BrowserGlyph final : public glw::Widget {
public:
    BrowserGlyph(Glyph glyph, float extent) : glyph_(glyph), extent_(extent) {
        setMinimumSize({extent, extent});
        setMaximumSize({extent, extent});
        setAlignment(glw::Alignment::Center, glw::Alignment::Center);
        setHitTestVisible(false);
    }
    void setGlyph(Glyph glyph) {
        glyph_ = glyph;
        invalidatePaint();
    }

private:
    void paint(glw::PaintContext& context) override {
        const auto& theme = context.ui.theme;
        const auto& palette = theme.palette;
        const bool folder = glyph_ == Glyph::Folder;
        const auto ink = glyph_ == Glyph::Form ? theme.chart.series[1] : palette.accent;
        auto& p = context.painter;
        const glw::Rect box{0, 0, size().width, size().height};
        if (!folder) {
            p.fillRoundedRect(box, extent_ > 40 ? 11.0f : 7.0f, glw::mix(palette.layer, ink, .15f));
            p.strokeRoundedRect(box, extent_ > 40 ? 11.0f : 7.0f, 1.0f, glw::mix(palette.layer, ink, .28f));
        }

        const float side = extent_ * (folder ? .94f : .66f);
        p.pushTransform({side / 24.0f, {(box.width - side) / 2, (box.height - side) / 2}});
        if (folder) {
            const glw::Point top[]{{2, 19}, {2, 5}, {9, 5}, {12, 8}, {21, 8}};
            const glw::Point opening[]{{2, 19}, {6, 11}, {23, 11}, {19, 19}};
            p.drawPolyline(top, 1.6f, ink);
            p.drawPolygon(opening, 1.6f, ink);
        } else {
            p.strokeRoundedRect({2, 4, 20, 16}, 3, 1.35f, ink);
            p.drawLine({2.8f, 8.4f}, {21.2f, 8.4f}, 1.0f, glw::withAlpha(ink, .48f));
            p.fillCircle({5.4f, 6.3f}, .65f, ink);
            p.fillCircle({8.0f, 6.3f}, .65f, ink);
            if (glyph_ == Glyph::Terminal) {
                const glw::Point prompt[]{{6, 11}, {9.5f, 14}, {6, 17}};
                p.drawPolyline(prompt, 1.5f, ink);
                p.drawLine({12, 17}, {17, 17}, 1.5f, ink);
            } else {
                p.fillRoundedRect({5, 11, 5, 6}, 1, glw::withAlpha(ink, .65f));
                p.strokeRoundedRect({12, 11, 7, 2.3f}, .6f, .85f, ink);
                p.strokeRoundedRect({12, 14.7f, 7, 2.3f}, .6f, .85f, ink);
            }
        }
        p.popTransform();
    }

    Glyph glyph_;
    float extent_;
};

class Chevron final : public glw::Widget {
public:
    Chevron() {
        setMinimumSize({12, 20});
        setMaximumSize({12, 20});
        setAlignment(glw::Alignment::Center, glw::Alignment::Center);
        setHitTestVisible(false);
    }
private:
    void paint(glw::PaintContext& context) override {
        const float middle = size().height / 2;
        const float start = rightToLeft() ? 8.0f : 4.0f;
        const glw::Point arrow[]{{start, middle - 4}, {12 - start, middle}, {start, middle + 4}};
        context.painter.drawPolyline(arrow, 1.4f, context.ui.theme.palette.mutedText);
    }
};

class ProjectRow final : public glw::Widget {
public:
    explicit ProjectRow(bool large) {
        stack(*this, glw::Orientation::Horizontal, large ? 14.0f : 10.0f);
        icon_ = &add(std::make_unique<BrowserGlyph>(Glyph::Terminal, large ? 56.0f : 32.0f));
        auto text = std::make_unique<glw::Widget>();
        stack(*text, glw::Orientation::Vertical, 3.0f);
        text->setStretch(1);
        text->setAlignment(glw::Alignment::Stretch, glw::Alignment::Center);
        title_ = &text->add(std::make_unique<glw::Label>(glw::Label::Props{.fontSize = large ? 17.0f : 0.0f, .elide = true}));
        description_ = &text->add(std::make_unique<glw::Label>(glw::Label::Props{.fontSize = 12.0f, .muted = true, .elide = true}));
        add(std::move(text));
        add(std::make_unique<Chevron>());
    }
    void show(Glyph glyph, glw::LocalizedText title, glw::LocalizedText description) {
        icon_->setGlyph(glyph);
        title_->setText(std::move(title));
        description_->setText(std::move(description));
    }

private:
    BrowserGlyph* icon_;
    glw::Label* title_;
    glw::Label* description_;
};

class ProjectCard final : public glw::Button {
public:
    ProjectCard(ProjectType type, glw::LocalizedText title, glw::LocalizedText description,
                std::function<void()> open, bool compact = false)
        : Button(title, std::move(open)), compact_(compact) {
        label().setVisible(false);
        setAlignment(glw::Alignment::Stretch, glw::Alignment::Stretch);
        setMinimumSize({0, compact ? 52.0f : 92.0f});
        setCursor(glw::platform::Cursor::Pointer);
        auto row = std::make_unique<ProjectRow>(!compact);
        row->show(projectGlyph(type), std::move(title), std::move(description));
        add(std::move(row));
    }

private:
    void onRootChanged() override { onStyleChanged(); }
    void onStyleChanged() override {
        const auto* ui = context();
        if (!ui) {
            Button::onStyleChanged();
            return;
        }
        const auto& palette = ui->theme.palette;
        const auto face = glw::mix(palette.layer, palette.surface, .7f);
        auto style = ui->theme.button;
        style.background = {.normal = face, .hovered = glw::mix(face, palette.accent, .09f),
                            .pressed = glw::mix(face, palette.accent, .17f)};
        style.border = {.normal = palette.border, .hovered = glw::mix(palette.border, palette.accent, .55f),
                        .pressed = palette.accent, .focused = palette.accent};
        style.padding = compact_ ? glw::Insets{10, 5, 10, 5} : glw::Insets{14, 10, 14, 10};
        setStyle(style);
    }
    bool compact_;
};

// GridLayout measures its row with unbounded height. Only the viewport
// participates in that measurement, even when a level has many projects.
class ExampleList final : public glw::ScrollArea {
    glw::Size measureContent(glw::Size available) override {
        return ScrollArea::measureContent({available.width, std::min(available.height, 104.0f)});
    }
};

class RecentList final : public glw::ListView {
public:
    using Open = std::function<void(RecentList&, const std::string&)>;

    RecentList(std::vector<std::string> paths, Open open) : paths_(std::move(paths)), open_(std::move(open)) {
        std::vector<glw::LocalizedText> names;
        for (const auto& path : paths_)
            names.emplace_back(fg::file::utf8(fg::file::path(path).filename()));
        model_ = std::make_shared<glw::StringListModel>(std::move(names));
        setModel(model_);
        setDelegate(std::make_unique<Delegate>(paths_));
        setRowHeight(rowHeight);
        setEditTriggers(glw::EditTriggers::None);
        setOnActivated([this](std::size_t row) { openRow(row); });
    }

    void removePath(const std::string& path) {
        const auto item = std::ranges::find(paths_, path);
        if (item == paths_.end()) return;
        const auto row = static_cast<std::size_t>(item - paths_.begin());
        paths_.erase(item);
        model_->remove(row);
    }

    bool empty() const { return paths_.empty(); }

private:
    static constexpr float rowHeight = 51.0f;

    class Delegate final : public glw::ListDelegate {
    public:
        explicit Delegate(const std::vector<std::string>& paths) : paths_(paths) {}
        std::unique_ptr<glw::Widget> makeRow() override {
            auto row = std::make_unique<ProjectRow>(false);
            row->setPadding({7, 4, 7, 4});
            return row;
        }
        void bindRow(glw::Widget& row, std::size_t index) override {
            const auto& path = paths_[index];
            const auto file = fg::file::path(path);
            static_cast<ProjectRow&>(row).show(projectGlyph(projectType(path)), fg::file::utf8(file.filename()),
                                              fg::file::utf8(file.parent_path()));
        }
    private:
        const std::vector<std::string>& paths_;
    };

    void openRow(std::size_t row) {
        open_(*this, paths_[row]);
    }

    glw::Size measureContent(glw::Size available) override {
        auto size = ListView::measureContent(available);
        // The history scrolls within its panel, so its length cannot size the browser's grid row.
        size.height = std::min(size.height, 2 * rowHeight);
        return size;
    }

    void onMouse(glw::MouseEvent& event) override {
        const bool left = event.button == glw::platform::MouseButton::Left;
        if (left && event.type == glw::MouseEventType::Press)
            pressed_ = event.clicks == 1 ? itemAt(event.position) : std::nullopt;
        ListView::onMouse(event);
        if (left && event.type == glw::MouseEventType::Release) {
            if (const auto row = std::exchange(pressed_, std::nullopt); row && row == itemAt(event.position))
                openRow(*row);
        }
    }

    std::vector<std::string> paths_;
    Open open_;
    std::shared_ptr<glw::StringListModel> model_;
    std::optional<std::size_t> pressed_;
};

std::unique_ptr<glw::Card> panel() {
    auto card = std::make_unique<glw::Card>();
    stack(*card, glw::Orientation::Vertical, 14.0f);
    card->setPadding(glw::Insets::all(20));
    card->setStretch(1);
    return card;
}

// Both cards occupy a single grid row. Include all fixed rows of the taller
// card in the window minimum, including optional actions and themed padding.
class BrowserPage final : public glw::Widget {
    glw::Size leastSize() const override {
        auto least = Widget::leastSize();
        for (const auto& card : children())
            least.height = std::max(least.height, card->minimumLayoutSize().height + padding().vertical());
        return least;
    }
};
}

ProjectType projectType(const std::string& path) {
    auto extension = fg::file::utf8(fg::file::path(path).extension());
    std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".flowui" ? ProjectType::Form : ProjectType::Script;
}

ProjectBrowser::ProjectBrowser(glw::Application& app, bool formsAvailable)
    : app_(app), formsAvailable_(formsAvailable) {
    const auto folder = app_.platform().preferencesFolder("FlowGraph", "FlowGraph Studio");
    if (folder.empty()) return;
    settings_.setPath(folder + "projects.json");
    settings_.load();
    if (!settings_.contains("recentProjects")) {
        glw::Settings studio(folder + "settings.json");
        if (studio.load()) settings_.setStrings("recentProjects", studio.strings("recentFiles"));
    }
}

std::unique_ptr<glw::Widget> ProjectBrowser::examplePage() {
    auto page = std::make_unique<glw::Widget>();
    stack(*page, glw::Orientation::Vertical, 10);
    page->setPadding(glw::Insets::all(10));
    auto& level = page->add(std::make_unique<glw::ComboBox>());
    auto& scroll = page->add(std::make_unique<ExampleList>());
    scroll.setStretch(1);
    auto cards = std::make_unique<glw::Widget>();
    stack(*cards, glw::Orientation::Vertical, 6);
    std::vector<glw::LocalizedText> levels;
    const auto group = [&](glw::LocalizedText name) -> glw::Widget& {
        levels.push_back(std::move(name));
        auto& list = cards->add(std::make_unique<glw::Widget>());
        stack(list, glw::Orientation::Vertical, 4);
        list.setAlignment(glw::Alignment::Stretch, glw::Alignment::Start);
        list.setVisible(levels.size() == 1);
        return list;
    };
    const auto add = [this](glw::Widget& list, examples::Project project, glw::LocalizedText name,
                            glw::LocalizedText description) {
        const auto type = projectType(project.file);
        auto& card = list.add(std::make_unique<ProjectCard>(type, name, description, [this, project, type] {
            try {
                auto path = createProjectCopy(app_.platform().preferencesFolder("FlowGraph", "FlowGraph Studio"),
                                              "Examples", project.file, std::string(project.document));
                open(type, std::move(path), {}, false);
            } catch (const std::exception& error) {
                warn(error.what());
            }
        }, true));
        card.setToolTip(glw::ToolTip{.title = type == ProjectType::Form ? tr("FlowGUI Form") : tr("Flow Script"),
                                     .text = std::move(description)});
    };
    auto& beginner = group(tr("Beginner"));
    add(beginner, examples::hello, tr("Hello"), tr("Print a greeting and count to five."));
    add(beginner, examples::fizzbuzz, "FizzBuzz", tr("Use a loop and branch on multiples of 3 and 5."));
#ifdef FG_STUDIO_FLOWGUI
    if (formsAvailable_)
        add(beginner, examples::TrailJournal, tr("Trail Journal"), tr("Move a slider to track distance walked."));
#endif
    auto& intermediate = group(tr("Intermediate"));
    add(intermediate, examples::fibonacci, tr("Fibonacci"), tr("Trace a recursive function."));
    add(intermediate, examples::inventory, tr("Inventory"), tr("Update an inventory with arrays and maps."));
#ifdef FG_STUDIO_FLOWGUI
    if (formsAvailable_) {
        add(intermediate, examples::Charts, tr("Live Charts"), tr("Update docked charts with a timer."));
        add(intermediate, examples::TicketDesks, tr("Ticket Desks"), tr("Share ticket numbers across two windows."));
#ifdef FG_STUDIO_FILESYSTEM
        auto& advanced = group(tr("Advanced", "examples.advanced"));
        add(advanced, examples::DiskAnalyser, tr("Disk Analyser"), tr("Choose a folder to explore disk usage."));
#endif
    }
#endif
    level.setItems(std::move(levels));
    level.setOnChanged([&scroll](std::size_t index) {
        const auto& lists = scroll.content()->children();
        for (std::size_t i = 0; i < lists.size(); ++i) lists[i]->setVisible(i == index);
        scroll.setOffset({});
    });
    scroll.setContent(std::move(cards));
    return page;
}

glw::Window& ProjectBrowser::show(OpenProject openProject, std::function<void(glw::Widget&)> samples, const std::string& error) {
    openProject_ = std::move(openProject);
    auto page = std::make_unique<BrowserPage>();
    page->setLayout(std::make_unique<glw::GridLayout>(
        std::vector<glw::GridColumn>{{.stretch = 4, .minimum = 272}, {.stretch = 5, .minimum = 296}}, 16.0f));
    page->setPadding(glw::Insets::all(20));
    page->setMinimumSize({624, 370});

    auto create = panel();
    create->add(std::make_unique<glw::Label>(glw::Label::Props{.text = tr("New Project"), .fontSize = 21.0f}));
    const auto addChoice = [&](ProjectType type, glw::LocalizedText title, glw::LocalizedText description) {
        create->add(std::make_unique<ProjectCard>(type, std::move(title), std::move(description),
                                                  [this, type] { open(type, {}); }));
    };
    addChoice(ProjectType::Script, tr("Flow Script"), tr("Create a command-line script."));
    if (formsAvailable_) addChoice(ProjectType::Form, tr("FlowGUI Form"), tr("Design a graphical application."));
    if (samples) create->add(std::make_unique<glw::Button>(tr("Tutorial Samples"), [this, samples = std::move(samples)] {
        if (window_ && window_->ui().content()) samples(*window_->ui().content());
    }));
    create->add(std::make_unique<glw::Button>(tr("Extensions…"), [this] {
        if (window_ && window_->ui().content()) showExtensions(app_, *window_->ui().content());
    }));
    page->add(std::move(create));

    auto existing = panel();
    auto header = std::make_unique<glw::Widget>();
    stack(*header, glw::Orientation::Horizontal, 10.0f);
    auto title = std::make_unique<glw::Label>(glw::Label::Props{.text = tr("Open Project"), .fontSize = 21.0f, .elide = true});
    title->setStretch(1);
    title->setAlignment(glw::Alignment::Stretch, glw::Alignment::Center);
    header->add(std::move(title));
    auto browse = std::make_unique<glw::Button>(tr("Browse…"), [this] { chooseFile(); });
    stack(*browse, glw::Orientation::Horizontal, 7.0f);
    browse->label().setVisible(false);
    browse->add(std::make_unique<BrowserGlyph>(Glyph::Folder, 19.0f));
    auto browseText = std::make_unique<glw::Label>(tr("Browse…"));
    browseText->setAlignment(glw::Alignment::Start, glw::Alignment::Center);
    browse->add(std::move(browseText));
    browse->setMinimumSize({0, 34});
    header->add(std::move(browse));
    existing->add(std::move(header));
    auto& tabs = existing->add(std::make_unique<glw::TabView>(glw::TabView::Props{.closable = false, .movable = false}));
    tabs.setStretch(1);
    auto history = std::make_unique<glw::Widget>();
    stack(*history, glw::Orientation::Vertical, 0);

    auto paths = settings_.strings("recentProjects");
    if (!formsAvailable_) std::erase_if(paths, [](const auto& path) { return projectType(path) == ProjectType::Form; });
    auto& empty = history->add(std::make_unique<glw::Label>(
        glw::Label::Props{.text = tr("No recent projects."), .muted = true}));
    empty.setPadding({7, 5, 7, 5});
    empty.setVisible(paths.empty());
    auto& recent = history->add(std::make_unique<RecentList>(std::move(paths),
        [this, &empty](RecentList& list, const std::string& path) {
            open(projectType(path), path, [this, &list, &empty, path] {
                forgetRecent(path);
                list.removePath(path);
                list.setVisible(!list.empty());
                empty.setVisible(list.empty());
            });
        }));
    recent.setStretch(1);
    recent.setVisible(!recent.empty());
    tabs.addTab(tr("Recent Projects"), std::move(history));
    tabs.addTab(tr("Examples"), examplePage());
    if (!recent.empty()) tabs.setCurrent(0);
    page->add(std::move(existing));

    window_ = &app_.openWindow({.title = tr("FlowStudio — Project Browser"), .size = {850, 480}}, std::move(page));
    window_->setOnCloseRequested([this] {
        window_ = nullptr;
        return true;
    });
    if (!error.empty()) warn(error);
    return *window_;
}

void ProjectBrowser::remember(const std::string& path) {
    if (path.empty() || settings_.path().empty()) return;
    std::error_code error;
    const auto full = std::filesystem::absolute(fg::file::path(path), error);
    const auto key = error ? path : fg::file::utf8(full.lexically_normal());
    auto recent = settings_.strings("recentProjects");
    std::erase(recent, key);
    recent.insert(recent.begin(), key);
    if (recent.size() > recentLimit) recent.resize(recentLimit);
    settings_.setStrings("recentProjects", recent);
    settings_.save();
}

void ProjectBrowser::close() {
    if (window_) std::exchange(window_, nullptr)->close();
}

void ProjectBrowser::forgetRecent(const std::string& path) {
    auto recent = settings_.strings("recentProjects");
    std::erase(recent, path);
    settings_.setStrings("recentProjects", recent);
    if (!settings_.path().empty()) settings_.save();
}

void ProjectBrowser::chooseFile() {
    const auto name = app_.translator().resolve(formsAvailable_ ? tr("Flow projects") : tr("FlowGraph scripts"));
    std::vector<glw::platform::FileFilter> filters{{name, formsAvailable_ ? "flow;flowui" : "flow"}};
    app_.showFileDialog({.kind = glw::platform::FileDialogKind::Open, .title = app_.translator().resolve(tr("Open Project…")),
                         .filters = std::move(filters)},
        [this, live = std::weak_ptr(lifetime_)](glw::platform::FileDialogResult result) {
            if (live.expired() || !window_) return;
            if (result.failed()) warn(result.error);
            else if (!result.files.empty()) {
                const auto& path = result.files.front();
                open(projectType(path), path);
            }
        }, window_);
}

void ProjectBrowser::open(ProjectType type, std::string path, std::function<void()> forgetMissing, bool introduction) {
    app_.post([this, live = std::weak_ptr(lifetime_), window = window_, type, introduction, path = std::move(path),
               forgetMissing = std::move(forgetMissing)] {
        if (live.expired() || !window_ || window_ != window) return;
        const auto missing = [&] {
            if (!forgetMissing) return false;
            std::error_code error;
            return std::filesystem::status(fg::file::path(path), error).type() == std::filesystem::file_type::not_found;
        };
        if (missing()) {
            forgetMissing();
            warn(app_.translator().resolve(tr("The project could not be found at {path}.").arg("path", path)));
            return;
        }
        try {
            openProject_(type, path, introduction);
            close();
        } catch (const std::exception& error) {
            if (missing()) forgetMissing();
            warn(error.what());
        }
    });
}

void ProjectBrowser::warn(const std::string& error) {
    if (window_ && window_->ui().content())
        glw::showMessage(*window_->ui().content(), tr("Could not open project"), glw::LocalizedText(error), {tr("Close")});
}

}
