// SPDX-License-Identifier: GPL-3.0-only
#include "ExtensionManager.hpp"
#include "Install.hpp"
#include "Online.hpp"
#include "ProjectStatus.hpp"
#include "FileIo.hpp"
#include <FlowGraphEditorCore/RunSession.hpp>
#include <FlowGraphGLEditor/Icons.hpp>
#include <FlowGraphGLEditor/Studio.hpp>
#include <GLWidgets/Widgets/Application.hpp>
#include <GLWidgets/Widgets/Button.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/ListView.hpp>
#include <GLWidgets/Widgets/ScrollArea.hpp>
#include <GLWidgets/Widgets/TabView.hpp>
#include <algorithm>
#include <array>
#include <fstream>
#include <chrono>

namespace flowstudio {
namespace {
using glw::tr;
using namespace fg::extensions;

glw::Label& descriptionLabel(glw::ScrollArea& scroll) {
    auto label = std::make_unique<glw::Label>(glw::Label::Props{.wrap = true});
    label->setAlignment(glw::Alignment::Stretch, glw::Alignment::Start);
    auto& result = *label;
    scroll.setContent(std::move(label));
    return result;
}

glw::Icon packageIcon(const Package& package, const glw::Icon& fallback) {
    if (package.origin == PackageOrigin::Catalog || package.manifest.icon.empty()) return fallback;
    // Bound the SVG input independently of the archive size. A bad thumbnail
    // must not prevent selecting or removing the extension.
    std::ifstream file(package.directory / fg::file::path(package.manifest.icon), std::ios::binary | std::ios::ate);
    const std::streamoff size = file.tellg();
    if (size <= 0 || size > 256 * 1024) return fallback;
    std::string svg(static_cast<std::size_t>(size), '\0');
    if (!file.seekg(0).read(svg.data(), size)) return fallback;
    try { return glw::Icon::fromSvg(svg); }
    catch (const std::exception&) { return fallback; }
}

class PackageRow final : public glw::Widget {
    struct Badge final : glw::Widget {
        glw::Icon icon;
        void paint(glw::PaintContext& context) override {
            const auto& palette = context.ui.theme.palette;
            icon.draw(context, {0, 0, size().width, size().height}, palette.text, palette.layer);
        }
    };
public:
    PackageRow() {
        setPadding({10, 4, 10, 4});
        setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Horizontal, 10.f));
        badge_ = &add(std::make_unique<Badge>());
        badge_->setMinimumSize({34, 34});
        badge_->setMaximumSize({34, 34});
        badge_->setAlignment(glw::Alignment::Center, glw::Alignment::Center);
        auto& text = add(std::make_unique<glw::Widget>());
        text.setStretch(1);
        text.setAlignment(glw::Alignment::Stretch, glw::Alignment::Center);
        text.setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical, 2.f));
        name_ = &text.add(std::make_unique<glw::Label>(glw::Label::Props{.elide = true}));
        publisher_ = &text.add(std::make_unique<glw::Label>(glw::Label::Props{.fontSize = 12, .muted = true, .elide = true}));
        version_ = &add(std::make_unique<glw::Label>(glw::Label::Props{.muted = true}));
        version_->setAlignment(glw::Alignment::Center, glw::Alignment::Center);
    }
    void bind(const std::string& name, glw::LocalizedText subtitle, glw::LocalizedText version, const glw::Icon& icon) {
        badge_->icon = icon;
        badge_->invalidatePaint();
        name_->setText(name);
        publisher_->setText(std::move(subtitle));
        version_->setText(std::move(version));
    }
private:
    Badge* badge_;
    glw::Label *name_, *publisher_, *version_;
};

class PackageRows final : public glw::ListDelegate {
public:
    explicit PackageRows(const Packages& items, const ProjectStatus* project = nullptr)
        : items_(items), project_(project), icons_(project ? project->entries.size() : items.size()) {}
    std::unique_ptr<glw::Widget> makeRow() override { return std::make_unique<PackageRow>(); }
    void bindRow(glw::Widget& widget, std::size_t index) override {
        auto& row = static_cast<PackageRow&>(widget);
        const auto* dep = project_ ? &project_->entries.at(index) : nullptr;
        if (dep && !dep->package) {
            row.bind(dep->id, dep->direct->version, tr("Unresolved"), fallback_);
            return;
        }
        const auto& item = dep ? *dep->package : items_.at(index);
        auto& icon = icons_[index];
        if (icon.empty()) icon = packageIcon(item, fallback_);
        const auto& m = item.manifest;
        auto subtitle = glw::LocalizedText(m.publisher);
        if (dep) subtitle = !dep->direct ? tr("Indirect dependency") :
                            dep->direct->inferred ? tr("Used by the project") : tr("Added manually");
        row.bind(m.name, std::move(subtitle), m.version.str(), icon);
    }
private:
    const Packages& items_;
    const ProjectStatus* project_;
    std::vector<glw::Icon> icons_;
    glw::Icon fallback_ = fged::gl::studioIcon("extensions");
};

class ManagerPanel final : public glw::Widget {
    static constexpr float rowHeight = 52.f;
    enum Page : std::size_t { Installed, Discover, Updates, Project, PageCount };
    struct PageData {
        glw::ListView* list = nullptr;
        glw::Label* empty = nullptr;
        Packages items;
        std::vector<std::size_t> releases;
    };
public:
    ManagerPanel(ExtensionManager& manager, glw::Application& app, fged::gl::Studio* project,
                 Requirements required = {}, const std::string& problem = {})
        : manager_(manager), app_(app), project_(project), required_(std::move(required)) {
        setMinimumSize({400, required_.empty() ? 366.f : 205.f});
        setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical, 10.f));
        if (!required_.empty()) {
            problem_ = &add(std::make_unique<glw::Label>(glw::Label::Props{.text = problem, .wrap = true}));
        } else {
            tabs_ = &add(std::make_unique<glw::TabView>(glw::TabView::Props{.closable = false, .movable = false}));
            tabs_->setMargin({0, 4, 0, 0});
            tabs_->setStretch(1);
            tabs_->setMinimumSize({0, 2 * rowHeight + 44});
            tabs_->setMaximumSize({1000, 4 * rowHeight + 44});
            addPage(Installed, tr("Installed"));
            addPage(Discover, tr("Discover"));
            addPage(Updates, tr("Updates"));
            if (project_) addPage(Project, tr("Project"));
            tabs_->setCurrent(Installed);
        }
        summary_ = &add(std::make_unique<glw::ScrollArea>());
        // Keep the list and actions in place when the selection changes.
        summary_->setFixedHeight(84.f);
        details_ = &descriptionLabel(*summary_);
        auto actions = std::make_unique<glw::Widget>();
        actions->setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Horizontal, 8.f));
        install_ = &actions->add(std::make_unique<glw::Button>(tr("Install from file…"), [this] { choose(); }));
        download_ = &actions->add(std::make_unique<glw::Button>(tr("Install…"), [this] { review(); }));
        reload_ = &actions->add(std::make_unique<glw::Button>(tr("Refresh"), [this] { fetchCatalog(); }));
        if ((!required_.empty() || project_) && client_.configured())
            restore_ = &actions->add(std::make_unique<glw::Button>(tr("Check catalog…"), [this] { fetchCatalog(); }));
        if (project_) {
            toggle_ = &actions->add(std::make_unique<glw::Button>(tr("Add to project"), [this] { toggle(); }));
            locate_ = &actions->add(std::make_unique<glw::Button>(tr("Show in Installed"), [this] {
                const auto* item = current();
                if (!item) return;
                const auto& items = pages_[Installed].items;
                const auto it = std::ranges::find(items, item->directory, &Package::directory);
                if (it == items.end()) return;
                tabs_->setCurrent(Installed);
                pages_[Installed].list->setCurrent(static_cast<std::size_t>(it - items.begin()));
            }));
        }
        remove_ = &actions->add(std::make_unique<glw::Button>(tr("Uninstall…"), [this] { remove(); }));
        add(std::move(actions));
        status_ = &add(std::make_unique<glw::Label>(glw::Label::Props{.muted = true, .wrap = true}));
        if (!tabs_) {
            describe();
            return;
        }
        refresh();
        tabs_->setOnCurrentChanged([this](auto index) {
            if (!index) return;
            page_ = static_cast<Page>(*index);
            if (page_ == Project) showProject();
            else if (page_ != Installed && !catalog_ && client_.configured()) fetchCatalog();
            else describe();
        });
        if (project_ && !project_->document().extensionError().empty()) tabs_->setCurrent(Project);
    }

    ~ManagerPanel() override {
        life_.reset();
        stop_.request_stop();
    }

private:
    void addPage(Page index, glw::LocalizedText title) {
        auto& page = pages_[index];
        auto body = std::make_unique<glw::Widget>();
        body->setPadding(glw::Insets::all(6.f));
        body->setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical, 0.f));
        page.list = &body->add(std::make_unique<glw::ListView>());
        page.list->setRowHeight(rowHeight);
        page.list->setStretch(1);
        page.list->setEditTriggers(glw::EditTriggers::None);
        page.list->setOnCurrentChanged([this, index](auto) { if (page_ == index) describe(); });
        page.empty = &body->add(std::make_unique<glw::Label>(glw::Label::Props{.muted = true, .wrap = true}));
        page.empty->setAlignment(glw::Alignment::Center, glw::Alignment::Center);
        page.empty->setStretch(1);
        tabs_->addTab(std::move(title), std::move(body));
    }

    void bind(Page index, const std::filesystem::path& selected = {}) {
        auto& page = pages_[index];
        std::vector<glw::LocalizedText> names;
        std::size_t row = 0;
        for (const auto& item : page.items) {
            if (!selected.empty() && selected == item.directory) row = names.size();
            names.emplace_back(item.manifest.name);
        }
        if (index == Project)
            for (const auto& dep : dependencies_.entries) names.emplace_back(dep.id);
        const bool empty = names.empty();
        page.list->setDelegate(std::make_unique<PackageRows>(page.items, index == Project ? &dependencies_ : nullptr));
        page.list->setModel(std::make_shared<glw::StringListModel>(std::move(names)));
        page.list->setVisible(!empty);
        page.empty->setVisible(empty);
        if (!empty) page.list->setCurrent(row);
        else if (index == page_) describe();
    }

    void showProject() {
        auto& doc = project_->document();
        dependencies_ = {};
        projectRequirements_.clear();
        try {
            auto snapshot = doc.script();
            if (doc.updateExtensions) doc.updateExtensions(snapshot);
            projectRequirements_ = std::move(snapshot.extensions);
            dependencies_ = inspectProject(projectRequirements_, applicationCandidates(applicationPluginPath()), Host::current());
        } catch (const std::exception& e) { dependencies_.problem = e.what(); }
        pages_[Project].empty->setText(tr("No project extensions."));
        bind(Project);
    }

    const ProjectDependency* dependency() const {
        const auto index = pages_[Project].list->current();
        return index && *index < dependencies_.entries.size() ? &dependencies_.entries[*index] : nullptr;
    }

    void showOffers() {
        for (auto index : {Discover, Updates}) {
            auto& page = pages_[index];
            page.items.clear();
            page.releases.clear();
            if (catalog_) {
                page.releases = catalog_->offers(pages_[Installed].items, Host::current(), index == Updates);
                for (const auto i : page.releases)
                    page.items.push_back({catalog_->releases()[i].manifest, {}, PackageOrigin::Catalog});
            }
            page.empty->setText(!client_.configured() ? tr("The online catalog is not configured in this build.") :
                !catalog_ ? tr("Refresh to check the catalog.") :
                index == Updates ? tr("No updates available.") : tr("No new compatible extensions."));
            bind(index);
        }
    }

    void refresh(const std::filesystem::path& selected = {}) {
        if (problem_) {
            try {
                resolve(required_, applicationCandidates(applicationPluginPath()), Host::current());
                problem_->setText(tr("All required extensions are available."));
                details_->setText(tr("Choose Retry open to continue."));
                if (restore_) restore_->setVisible(false);
                install_->setVisible(false);
                if (auto* dialog = dynamic_cast<glw::Dialog*>(root()->content())) dialog->button(1)->setEnabled(false);
            } catch (const std::exception& e) { problem_->setText(e.what()); }
            status_->setText("");
            return;
        }
        std::string errors;
        auto packages = bundledPackages(applicationPluginPath());
        for (auto& package : installed(extensionHome(), &errors))
            packages.push_back(std::move(package));
        const bool restoreProject = page_ == Project;
        tabs_->setCurrent(Installed);
        pages_[Installed].items = std::move(packages);
        pages_[Installed].empty->setText(tr("No extensions installed."));
        bind(Installed, selected);
        showOffers();
        if (restoreProject) tabs_->setCurrent(Project);
        if (!errors.empty()) status_->setText(errors);
    }

    static bool selected(const fg::ExtensionRequirement& entry, const Manifest& m) {
        return entry.resolved.empty() ? VersionRange::parse(entry.version).contains(m.version)
                                      : entry.resolved == m.version.str();
    }

    const Package* current() const {
        if (!tabs_) return nullptr;
        if (page_ == Project) {
            const auto* dep = dependency();
            return dep && dep->package ? &*dep->package : nullptr;
        }
        const auto& page = pages_[page_];
        const auto index = page.list->current();
        return index && *index < page.items.size() ? &page.items[*index] : nullptr;
    }

    void describe() {
        const auto* item = current();
        const bool optional = item && item->origin == PackageOrigin::Installed;
        summary_->setOffset({});
        const bool online = page_ == Discover || page_ == Updates;
        const bool missing = page_ == Project && !dependencies_.problem.empty();
        const bool blocked = project_ && !project_->document().extensionError().empty();
        install_->setVisible(page_ == Installed || missing);
        reload_->setVisible(online && client_.configured());
        download_->setVisible(online && item);
        remove_->setVisible(page_ == Installed && optional);
        if (toggle_) toggle_->setVisible(page_ == Installed && optional && !blocked);
        if (locate_) locate_->setVisible(page_ == Project && item && item->origin != PackageOrigin::Staged);
        if (restore_) restore_->setVisible(!required_.empty() || missing);
        status_->setText(project_ ? tr("Save the project to keep your extension choices.")
                                  : tr("Open a project and choose File → Extensions to use an installed version."));
        if (!required_.empty()) {
            details_->setText(tr("Install the missing extensions or choose Open Anyway to edit without running or previewing. Reopen after installation to enable execution."));
            status_->setText("");
            return;
        }
        if (page_ == Project) {
            const auto* dep = dependency();
            std::string info;
            if (dep) {
                info = dep->id;
                if (dep->direct) {
                    info += "   " + dep->direct->version;
                    if (!dep->direct->resolved.empty())
                        info += "\n" + app_.translator().resolve(tr("Recorded version: {version}").arg("version", dep->direct->resolved));
                }
                if (item && !item->manifest.description.empty()) info += "\n" + item->manifest.description;
                if (!dep->problem.empty() && dep->problem != dependencies_.problem) info += "\n" + dep->problem;
            }
            details_->setText(std::move(info));
            if (missing) status_->setText(dependencies_.problem);
            else if (blocked) status_->setText(tr("Reopen the project to enable execution."));
            else status_->setText(tr("Manage project versions in Installed. Save the project to keep changes."));
            return;
        }
        if (!item) {
            details_->setText(page_ == Installed ? tr("No extensions installed. Choose a trusted .fgext package to get started.") :
                tr("You can install a trusted .fgext file from the Installed tab."));
            status_->setText("");
            return;
        }
        const auto& m = item->manifest;
        auto text = m.id + "   ·   " + m.platform + " / " + m.architecture + "   ·   ABI " + std::to_string(m.pluginAbi);
        if (!m.description.empty()) text += "\n" + m.description;
        for (const auto& dep : m.dependencies) text += "\n" + dep.id + "   " + dep.version.str();
        if (page_ != Installed) {
            const auto& page = pages_[page_];
            const auto& release = catalog_->releases().at(page.releases.at(*page.list->current()));
            text += "\n" + release.license + "   ·   " + std::to_string((release.bytes + 1023) / 1024) + " KiB";
            if (!release.notes.empty()) text += "\n" + release.notes;
            for (const auto& capability : m.capabilities) text += "\n" + capability;
            details_->setText(text);
            download_->setText(page_ == Updates ? tr("Update…") : tr("Install…"));
            status_->setText(tr("Installation keeps existing versions and does not change project settings."));
            return;
        }
        details_->setText(text);
        if (blocked) {
            status_->setText(tr("Reopen the project after installing missing extensions."));
            return;
        }
        if (!optional) {
            status_->setText(tr("Included with FlowGraph. Always available and updated with the application."));
            return;
        }
        const auto reason = m.incompatibility(Host::current());
        if (!reason.empty()) status_->setText(reason);
        if (!project_) return;
        const auto& requirements = project_->document().script().extensions;
        auto entry = std::ranges::find(requirements, m.id, &fg::ExtensionRequirement::id);
        const bool present = entry != requirements.end();
        const bool same = present && selected(*entry, m);
        toggle_->setText(same ? tr("Remove from project") : present ? tr("Use this version") : tr("Add to project"));
        toggle_->setEnabled(reason.empty());
        if (same && reason.empty()) status_->setText(tr("This version is selected for the current project."));
    }

    void toggle() {
        try {
            const auto* item = current();
            if (!item || item->origin != PackageOrigin::Installed) return;
            if (project_->runSession().isActive()) {
                status_->setText(tr("Stop the running project before changing extensions."));
                return;
            }
            auto& doc = project_->document();
            auto next = doc.script();
            const auto& m = item->manifest;
            const auto version = m.version.str();
            auto& reqs = next.extensions;
            auto entry = std::ranges::find(reqs, m.id, &fg::ExtensionRequirement::id);
            const bool present = entry != reqs.end();
            const bool remove = present && selected(*entry, m);
            if (remove) {
                reqs.erase(entry);
                if (doc.updateExtensions) doc.updateExtensions(next);
                if (std::ranges::find(reqs, m.id, &fg::ExtensionRequirement::id) != reqs.end()) {
                    status_->setText(tr("This project still uses nodes, types or controls from this extension."));
                    return;
                }
            } else {
                fg::ExtensionRequirement requirement{m.id, version, version, false};
                if (present) *entry = requirement;
                else reqs.push_back(requirement);
            }
            // Do not replace or unload live registry entries. A new direct
            // provider can be activated immediately in a stopped project.
            if (!present) doc.prepareExtensions(next);
            else applicationPackages(applicationPluginPath(), next);
            doc.edit("Project extensions", [&](auto& script) { script.extensions = std::move(reqs); });
            describe();
            status_->setText(present ? tr("Save and reopen the project to finish switching or unloading modules.")
                                     : tr("Extension added. Save the project to keep this choice."));
        } catch (const std::exception& e) { status_->setText(e.what()); }
    }

    void fetchCatalog() {
        if (!client_.configured()) return;
        describe();
        status_->setText(tr("Checking the signed catalog…"));
        background([client = client_, token = stop_.get_token()] {
            return std::make_shared<Catalog>(client.refresh(token));
        }, [this](auto catalog) {
            catalog_ = std::move(catalog);
            if (required_.empty()) showOffers();
            if (!required_.empty() || page_ == Project) review();
        });
    }

    void review() {
        const auto* item = current();
        if (!catalog_) return;
        try {
            auto requested = page_ == Project ? projectRequirements_ : required_;
            if (requested.empty()) {
                if (!item || item->origin != PackageOrigin::Catalog) return;
                const auto& m = item->manifest;
                requested.push_back({m.id, m.version.str(), ""});
            }
            auto plan = catalog_->downloads(requested, applicationCandidates(applicationPluginPath()), Host::current());
            if (plan.empty()) {
                status_->setText(tr("All required extensions are available."));
                return;
            }
            describe();
            std::uint64_t bytes = 0;
            std::string summary;
            for (const auto index : plan) {
                const auto& entry = catalog_->releases().at(index);
                const auto& manifest = entry.manifest;
                bytes += entry.bytes;
                summary += manifest.name + "  " + manifest.version.str() + "   ·   " + manifest.publisher +
                           "\n" + manifest.id + "   ·   " + entry.license + "   ·   " +
                           std::to_string((entry.bytes + 1023) / 1024) + " KiB\n\n";
            }
            auto body = std::make_unique<glw::Widget>();
            body->setMinimumSize({368, 168});
            body->setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical, 10.f));
            auto& scroll = body->add(std::make_unique<glw::ScrollArea>());
            scroll.setMinimumSize({0, 84});
            scroll.setMaximumSize({1000, 208});
            scroll.setStretch(1);
            descriptionLabel(scroll).setText(std::move(summary));
            auto warning = tr("Download {size} KiB and install all listed packages? These extensions can run native code with your permissions.")
                .arg("size", std::to_string((bytes + 1023) / 1024));
            body->add(std::make_unique<glw::Label>(glw::Label::Props{.text = warning, .wrap = true}));
            glw::showDialog(*this, {.title = tr("Install extensions"), .content = std::move(body),
                .buttons = {required_.empty() ? tr("Install") : tr("Install & Open"), tr("Cancel")}, .defaultButton = 1,
                .onClosed = [this, weak = std::weak_ptr(life_), catalog = catalog_, plan = std::move(plan)](auto choice) {
                    if (weak.expired() || choice != 0u) return;
                    status_->setText(tr("Downloading and verifying extensions…"));
                    background([client = client_, catalog, plan, token = stop_.get_token()] {
                        return client.installApproved(*catalog, plan, token);
                    }, [this](const Packages& result) {
                        if (required_.empty()) refresh(result.back().directory);
                        else if (auto* dialog = dynamic_cast<glw::Dialog*>(root()->content())) dialog->close(0);
                    });
                }});
        } catch (const std::exception& e) { status_->setText(e.what()); }
    }

    void busy(bool pending) {
        install_->setEnabled(!pending);
        if (tabs_) tabs_->setEnabled(!pending);
        reload_->setEnabled(!pending);
        if (restore_) restore_->setEnabled(!pending);
        if (locate_) locate_->setEnabled(!pending);
        if (!required_.empty() && root()) {
            if (auto* dialog = dynamic_cast<glw::Dialog*>(root()->content())) {
                dialog->button(0)->setEnabled(!pending);
                dialog->button(1)->setEnabled(!pending);
            }
        }
        download_->setEnabled(!pending);
        remove_->setEnabled(!pending);
        const auto* item = current();
        if (toggle_) toggle_->setEnabled(!pending && item && item->manifest.incompatibility(Host::current()).empty());
    }

    template<class Work, class Done>
    void background(Work work, Done done) {
        busy(true);
        manager_.start([this, live = std::weak_ptr(life_), app = &app_, work = std::move(work), done = std::move(done)] {
            try {
                auto result = work();
                app->post([this, live, result = std::move(result), done] {
                    if (live.expired()) return;
                    busy(false);
                    try { done(result); }
                    catch (const std::exception& e) { status_->setText(e.what()); }
                });
            } catch (const std::exception& e) {
                app->post([this, live, error = std::string(e.what())] {
                    if (live.expired()) return;
                    busy(false);
                    status_->setText(error);
                });
            }
        });
    }

    void choose() {
        app_.showFileDialog({.kind = glw::platform::FileDialogKind::Open,
            .title = app_.translator().resolve(tr("Install extension")),
            .filters = {{app_.translator().resolve(tr("FlowGraph extensions")), "fgext"}}},
            [this, live = std::weak_ptr(life_)](glw::platform::FileDialogResult result) {
                if (live.expired()) return;
                if (result.failed()) { status_->setText(result.error); return; }
                if (result.files.empty()) return;
                const auto file = fg::file::path(result.files.front());
                status_->setText(tr("Checking package…"));
                background([file] { return inspectArchive(file); }, [this, file](const ArchiveInfo& info) {
                    describe();
                    const auto& m = info.manifest;
                    if (auto reason = m.incompatibility(Host::current()); !reason.empty()) {
                        status_->setText(reason);
                        return;
                    }
                    auto prompt = tr("{name} by {publisher}\n{package} · {size} KiB unpacked\nSHA-256\n{hash}\n\nPublisher unverified. This extension can run native code with your permissions. Install only if you trust the source.")
                        .arg("name", m.name).arg("publisher", m.publisher).arg("package", m.id + "  " + m.version.str())
                        .arg("size", std::to_string((info.unpackedBytes + 1023) / 1024))
                        .arg("hash", info.sha256.substr(0, 32) + "\n" + info.sha256.substr(32));
                    glw::showDialog(*this, {.title = tr("Install extension"),
                        .content = std::make_unique<glw::Label>(glw::Label::Props{.text = std::move(prompt), .wrap = true}),
                        .buttons = {tr("Install"), tr("Cancel")}, .defaultButton = 1,
                        .onClosed = [this, weak = std::weak_ptr(life_), file, hash = info.sha256](auto choice) {
                            if (weak.expired() || choice != 0u) return;
                            status_->setText(tr("Installing…"));
                            background([file, hash] { return install(file, hash, extensionHome()); },
                                       [this](const Package& pkg) { refresh(pkg.directory); });
                        }});
                });
            });
    }

    void remove() {
        const auto* item = current();
        if (!item || item->origin != PackageOrigin::Installed) return;
        auto pkg = *item;
        glw::showDialog(*this, {.title = tr("Uninstall extension"),
            .content = std::make_unique<glw::Label>(glw::Label::Props{
                .text = tr("Remove {name}? Projects requiring this version may stop opening.")
                    .arg("name", pkg.manifest.id + "  " + pkg.manifest.version.str()), .wrap = true}),
            .buttons = {tr("Uninstall"), tr("Cancel")}, .defaultButton = 1,
            .onClosed = [this, weak = std::weak_ptr(life_), pkg](auto choice) {
                if (weak.expired() || choice != 0u) return;
                background([pkg] { uninstall(pkg, extensionHome()); return true; }, [this](bool) { refresh(); });
            }});
    }

    ExtensionManager& manager_;
    glw::Application& app_;
    fged::gl::Studio* project_;
    glw::TabView* tabs_ = nullptr;
    Page page_ = Installed;
    std::array<PageData, PageCount> pages_;
    ProjectStatus dependencies_;
    Requirements projectRequirements_;
    CatalogClient client_ = CatalogClient::official();
    std::shared_ptr<const Catalog> catalog_;
    glw::ScrollArea* summary_ = nullptr;
    glw::Label *details_ = nullptr, *status_ = nullptr, *problem_ = nullptr;
    glw::Button *install_ = nullptr, *toggle_ = nullptr, *remove_ = nullptr;
    glw::Button *download_ = nullptr, *reload_ = nullptr;
    glw::Button* restore_ = nullptr;
    glw::Button* locate_ = nullptr;
    Requirements required_;
    std::stop_source stop_;
    std::shared_ptr<int> life_ = std::make_shared<int>();
};
}

void ExtensionManager::start(std::function<void()> task) {
    std::erase_if(tasks_, [](const auto& pending) {
        return pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    });
    tasks_.push_back(std::async(std::launch::async, std::move(task)));
}

void ExtensionManager::show(glw::Application& app, glw::Widget& owner, fged::gl::Studio* project) {
    try {
        glw::showDialog(owner, {.title = tr("Extensions"), .content = std::make_unique<ManagerPanel>(*this, app, project),
                                .buttons = {tr("Close")}});
    } catch (const std::exception& e) {
        glw::showMessage(owner, tr("Extensions"), e.what(), {tr("Close")});
    }
}

bool ExtensionManager::restore(glw::Application& app, glw::Widget& owner, const fg::Script& script, Reopen retry) {
    if (script.extensions.empty()) return false;
    const auto candidates = applicationCandidates(applicationPluginPath());
    try {
        resolve(script.extensions, candidates, Host::current());
        return false; // Another error prevented opening the project.
    } catch (const std::exception& e) {
        return glw::showDialog(owner, {.title = tr("Project extensions"),
            .content = std::make_unique<ManagerPanel>(*this, app, nullptr, script.extensions, e.what()),
            .buttons = {tr("Retry open"), tr("Open Anyway"), tr("Cancel")}, .defaultButton = 2,
            .onClosed = [&app, retry = std::move(retry), reason = std::string(e.what())](auto result) {
                if (result == 0u || result == 1u)
                    app.post([retry, error = result == 1u ? reason : std::string{}] { retry(error); });
            }});
    }
}
} // namespace flowstudio
