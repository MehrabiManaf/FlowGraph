// SPDX-License-Identifier: GPL-3.0-only
#include "ExtensionManager.hpp"
#include "Install.hpp"
#include "FileIo.hpp"
#include <FlowGraphEditorCore/RunSession.hpp>
#include <FlowGraphGLEditor/Studio.hpp>
#include <GLWidgets/Widgets/Application.hpp>
#include <GLWidgets/Widgets/Button.hpp>
#include <GLWidgets/Widgets/ComboBox.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/ScrollArea.hpp>
#include <algorithm>
#include <thread>

namespace flowstudio {
namespace {
using glw::tr;
using namespace fg::extensions;

class ManagerPanel final : public glw::Widget {
public:
    ManagerPanel(glw::Application& app, fged::gl::Studio* project) : app_(app), project_(project) {
        setMinimumSize({400, 268});
        setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Vertical, 10.f));
        auto header = std::make_unique<glw::Widget>();
        header->setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Horizontal, 12.f));
        auto& title = header->add(std::make_unique<glw::Label>(glw::Label::Props{.text = tr("Installed"), .fontSize = 18}));
        title.setStretch(1);
        title.setAlignment(glw::Alignment::Stretch, glw::Alignment::Center);
        install_ = &header->add(std::make_unique<glw::Button>(tr("Install from file…"), [this] { choose(); }));
        add(std::move(header));
        list_ = &add(std::make_unique<glw::ComboBox>());
        list_->setOnChanged([this](std::size_t) { describe(); });
        auto& summary = add(std::make_unique<glw::ScrollArea>());
        summary.setMinimumSize({0, 92});
        summary.setMaximumSize({1000, 120});
        summary.setStretch(1);
        auto details = std::make_unique<glw::Label>(glw::Label::Props{.wrap = true});
        details_ = details.get();
        summary.setContent(std::move(details));
        auto actions = std::make_unique<glw::Widget>();
        actions->setLayout(std::make_unique<glw::StackLayout>(glw::Orientation::Horizontal, 8.f));
        if (project_) toggle_ = &actions->add(std::make_unique<glw::Button>(tr("Add to project"), [this] { toggle(); }));
        remove_ = &actions->add(std::make_unique<glw::Button>(tr("Uninstall…"), [this] { remove(); }));
        add(std::move(actions));
        status_ = &add(std::make_unique<glw::Label>(glw::Label::Props{.muted = true, .wrap = true}));
        refresh();
    }

    ~ManagerPanel() override {
        life_.reset();
        if (worker_.joinable()) worker_.join();
    }

private:
    void refresh(const std::filesystem::path& selected = {}) {
        std::string errors;
        items_ = installed(extensionHome(), &errors);
        std::vector<glw::LocalizedText> names;
        std::size_t index = 0;
        for (const auto& item : items_) {
            if (selected == item.directory) index = names.size();
            const auto& m = item.manifest;
            names.emplace_back(m.name + "   " + m.version.str() + "   ·   " + m.id);
        }
        list_->setItems(std::move(names));
        list_->setVisible(!items_.empty());
        if (!items_.empty()) list_->setCurrent(index);
        remove_->setVisible(!items_.empty());
        if (toggle_) toggle_->setVisible(!items_.empty());
        describe();
        if (!errors.empty()) status_->setText(errors);
    }

    static bool selected(const fg::ExtensionRequirement& entry, const Manifest& m) {
        return entry.resolved.empty() ? VersionRange::parse(entry.version).contains(m.version)
                                      : entry.resolved == m.version.str();
    }

    void describe() {
        status_->setText(project_ ? tr("Save the project to keep your extension choices.")
                                  : tr("Open a project and choose File → Extensions to use an installed version."));
        if (items_.empty()) {
            details_->setText(tr("No extensions installed. Choose a trusted .fgext package to get started."));
            return;
        }
        const auto& m = items_.at(list_->current()).manifest;
        auto text = m.publisher + "   ·   " + m.platform + " / " + m.architecture + "   ·   ABI " + std::to_string(m.pluginAbi);
        if (!m.description.empty()) text += "\n" + m.description;
        for (const auto& dep : m.dependencies) text += "\n" + dep.id + "   " + dep.version.str();
        details_->setText(text);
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
            if (project_->runSession().isActive()) {
                status_->setText(tr("Stop the running project before changing extensions."));
                return;
            }
            auto& doc = project_->document();
            auto next = doc.script();
            const auto& m = items_.at(list_->current()).manifest;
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
            else projectPackages(next);
            doc.edit("Project extensions", [&](auto& script) { script.extensions = std::move(reqs); });
            describe();
            status_->setText(present ? tr("Save and reopen the project to finish switching or unloading modules.")
                                     : tr("Extension added. Save the project to keep this choice."));
        } catch (const std::exception& e) { status_->setText(e.what()); }
    }

    void busy(bool pending) {
        install_->setEnabled(!pending);
        list_->setEnabled(!pending);
        remove_->setEnabled(!pending);
        if (toggle_) toggle_->setEnabled(!pending && !items_.empty() &&
            items_.at(list_->current()).manifest.incompatibility(Host::current()).empty());
    }

    template<class Work, class Done>
    void background(Work work, Done done) {
        busy(true);
        if (worker_.joinable()) worker_.join();
        worker_ = std::thread([this, live = std::weak_ptr(life_), app = &app_, work = std::move(work), done = std::move(done)] {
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
        auto pkg = items_.at(list_->current());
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

    glw::Application& app_;
    fged::gl::Studio* project_;
    glw::ComboBox* list_ = nullptr;
    glw::Label *details_ = nullptr, *status_ = nullptr;
    glw::Button *install_ = nullptr, *toggle_ = nullptr, *remove_ = nullptr;
    Packages items_;
    std::thread worker_;
    std::shared_ptr<int> life_ = std::make_shared<int>();
};
}

void showExtensions(glw::Application& app, glw::Widget& owner, fged::gl::Studio* project) {
    try {
        glw::showDialog(owner, {.title = tr("Extensions"), .content = std::make_unique<ManagerPanel>(app, project),
                                .buttons = {tr("Close")}});
    } catch (const std::exception& e) {
        glw::showMessage(owner, tr("Extensions"), e.what(), {tr("Close")});
    }
}
} // namespace flowstudio
