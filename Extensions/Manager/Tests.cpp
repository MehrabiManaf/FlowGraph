// SPDX-License-Identifier: MIT
#include "Install.hpp"
#include "ProjectStatus.hpp"
#include <FlowGraph/Runtime.hpp>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace fg::extensions;

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
template<class Action>
static void rejects(Action action, std::string_view message) {
    try { action(); }
    catch (const std::exception& error) {
        if (std::string_view(error.what()).find(message) != message.npos) return;
        throw;
    }
    throw std::runtime_error("Expected rejection: " + std::string(message));
}

int main(int argc, char** argv) {
    try {
        check(argc == 3, "Missing package directory or test update");
        auto host = Host::current();
        auto zip = fs::path(argv[1]) / ("Signal-1.0.0-" + host.platform + "-" + host.architecture + ".fgext");
        auto root = fs::current_path() / ("store-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        check(fs::create_directory(root), "Unable to allocate a temporary store");
        const auto info = inspectArchive(zip);
        check(info.manifest.id == "flowgraph.signal" && info.sha256.size() == 64 && info.unpackedBytes > 0, "preview");
        rejects([&] { install(zip, "unapproved", root); }, "SHA-256");
        check(fs::is_empty(root), "preview wrote to disk");
        auto rewrite = [&](std::string before, std::string after) {
            check(before.size() == after.size(), "fixture filename length");
            std::ifstream file(zip, std::ios::binary);
            std::string data{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
            auto i = data.find(before);
            check(i != data.npos, "Missing entry");
            while (i != data.npos) {
                data.replace(i, before.size(), after);
                i = data.find(before, i + after.size());
            }
            auto bad = root / "bad.fgext";
            std::ofstream(bad, std::ios::binary) << data;
            return bad;
        };
        rejects([&] { inspectArchive(rewrite("runtime/", "../evil/")); }, "path");
        rejects([&] { inspectArchive(rewrite("controls/Meter.flowui", "Controls/Meter.flowui")); }, "collision");
        rejects([&] { inspectArchive(rewrite("icon.svg", "gone.svg")); }, "Missing file: icon.svg");
        const auto pkg = install(zip, info.sha256, root);
        {
            const Requirements needs{{"flowgraph.signal", "^1.0.0", "1.0.0", true}};
            auto dependent = pkg;
            dependent.manifest.dependencies.push_back({"example.base", VersionRange::parse("1.0.0")});
            auto base = pkg;
            base.manifest.id = "example.base";
            const auto ok = inspectProject(needs, {base, dependent}, host);
            check(ok.problem.empty() && ok.entries.size() == 2 && ok.entries[0].direct->inferred &&
                  !ok.entries[1].direct && ok.entries[1].id == "example.base", "Project dependency roles");
            const auto missing = inspectProject(needs, {dependent}, host);
            check(!missing.entries[0].package && missing.entries[0].problem.find("example.base") != std::string::npos,
                  "Missing transitive dependency");
            const auto partial = inspectProject({needs.front(), {"example.other", "1.0.0", ""}}, {pkg}, host);
            check(!partial.problem.empty() && partial.entries[0].package && !partial.entries[1].package,
                  "One missing requirement hid a valid package");
        }
        check(info.manifest.icon == "icon.svg" && fs::is_regular_file(pkg.directory / info.manifest.icon),
              "Installed package icon missing");
        check(installed(root).size() == 1 && fs::exists(pkg.directory / info.manifest.runtime), "discover installed package");
        rejects([&] { install(zip, info.sha256, root); }, "already installed");
        auto other = pkg;
        other.directory = root;
        rejects([&] { uninstall(other, root); }, "installed extension");
        {
            fg::Runtime first, second;
            loadModules(first, {pkg});
            loadModules(second, {pkg});
            check(first.registry().findNode("fn:Signal.Level") && !first.registry().findNode("fn:Signal.Meter Text"),
                  "script loaded the wrong module set");
            rejects([&] { uninstall(pkg, root); }, "busy");
            check(installed(root).size() == 1, "an active extension disappeared");
        }
        uninstall(pkg, root);
        check(installed(root).empty(), "uninstall");
        fs::remove_all(root);
        const auto home = extensionHome();
        check(home == fs::current_path() / "home" && !fs::exists(home), "Expected an isolated test home");
        const auto original = install(zip, info.sha256, home);
        const auto update = install(argv[2], inspectArchive(argv[2]).sha256, home);
        check(update.manifest.icon.empty(), "Optional icon should not carry over from the previous version");
        check(installed(home).size() == 2, "Update replaced a previous version");
        fg::Script script;
        script.extensions = {{"flowgraph.signal", "^1.0.0", "1.0.0", true}};
        check(projectPackages(script).at(0).directory == original.directory, "Recorded version ignored");
        script.extensions.front().resolved.clear();
        const auto selected = projectPackages(script);
        check(selected.size() == 2 && selected.front().origin == PackageOrigin::Bundled &&
              selected.front().manifest.id == "flowgraph.graphics" && selected.back().directory == update.directory,
              "Update must resolve the bundled renderer before loading the optional provider");
        uninstall(update, home);
        check(projectPackages(script).at(0).directory == original.directory, "Rollback failed");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
