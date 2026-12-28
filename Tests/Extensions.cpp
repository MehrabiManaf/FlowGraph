// SPDX-License-Identifier: MIT
#include <FlowGraphExtensions/Manifest.hpp>
#include <FlowGraphExtensions/Project.hpp>
#include <FlowGraph/Runtime.hpp>
#include <FlowGraph/Json.hpp>
#include <FlowGraph/Plugin.hpp>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace fg::extensions;
namespace fs = std::filesystem;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class F> void rejects(F action, std::string_view reason) {
    try {
        action();
    } catch (const std::exception& error) {
        if (std::string_view(error.what()).find(reason) != std::string_view::npos) return;
        throw;
    }
    throw std::runtime_error("expected rejection for " + std::string(reason));
}

void versions() {
    for (const auto* input : {"", "1.0", "1.02.0", "-1.2.3", "1.2.3.4", "0.0.4294967296", "1.2.3-beta"})
        rejects([&] { Version::parse(input); }, "expected");
    rejects([] { VersionRange::parse(">=1.0.0 <1.0.0"); }, "empty");
    rejects([] { VersionRange::parse("^4294967295.1.0"); }, "overflow");
    rejects([] { VersionRange::parse(">=0.1.0"); }, "range");
    const auto exact = VersionRange::parse("1.2.3");
    check(exact.contains({1,2,3}) && !exact.contains({1,2,4}), "exact version");
    const auto bounded = VersionRange::parse(">=0.9.2 <0.11.0");
    check(!bounded.contains({0,9,1}) && bounded.contains({0,9,2}) && bounded.contains({0,10,0}) &&
          !bounded.contains({0,11,0}), "numeric ordering and half-open bounds");
    check(VersionRange::parse("^1.2.3").str() == ">=1.2.3 <2.0.0", "major range");
    check(VersionRange::parse("^0.2.3").str() == ">=0.2.3 <0.3.0", "minor range");
    check(VersionRange::parse("^0.0.3").str() == ">=0.0.3 <0.0.4", "patch range");
}

const std::string sample = R"({
    "schemaVersion": 1, "id": "studio.meter", "name": "Meter", "publisher": "Studio", "version": "1.2.3",
    "compatibility": {"flowgraph": ">=0.8.0 <0.9.0", "platform": "linux", "architecture": "arm64", "pluginAbi": 4},
    "modules": {"runtime":"runtime/Meter.so", "gui":"controls/MeterUI.so"},
    "controls": ["controls/Meter.flowui"],
    "dependencies": [{"id": "studio.data", "version": "^1.2.0"}]
})";

void manifests() {
    const auto m = Manifest::parse(sample);
    check(m.id == "studio.meter" && m.dependencies.size() == 1 && m.dependencies[0].version.contains({1,3,0}),
          "runtime and dependency metadata");
    check(m.incompatibility({{0,8,5},4,"linux","arm64"}).empty(), "compatible target");
    check(!m.incompatibility({{0,9,0},4,"linux","arm64"}).empty(), "host version mismatch");
    check(!m.incompatibility({{0,8,0},5,"linux","arm64"}).empty(), "ABI mismatch");
    check(!m.incompatibility({{0,8,0},4,"windows","arm64"}).empty(), "platform mismatch");
    check(!m.incompatibility({{0,8,0},4,"linux","x64"}).empty(), "CPU mismatch");
    check(Host::current().pluginAbi == FG_PLUGIN_ABI_VERSION, "use the current plugin ABI");
    auto bad = [](const fg::Json& json, std::string_view field) {
        rejects([&] { Manifest::parse(json.dump()); }, field);
    };
    auto root = fg::Json::parse(sample);
    root.set("schemaVersion", 2);
    bad(root, "schemaVersion");
    root.set("schemaVersion", 1);
    root["compatibility"].set("pluginAbi", "4");
    bad(root, "pluginAbi");
    root["compatibility"].set("pluginAbi", 4);
    for (const auto* path : {"runtime/../Other.so", "/outside.so", "C:/Meter.so", "runtime//Meter.so",
                            "runtime/Meter.dll", "runtime/CON.so", "runtime/Meter:other.so", "runtime/a\\b.so"}) {
        root["modules"].set("runtime", path);
        bad(root, "runtime");
    }
    root = fg::Json::parse(sample);
    root["modules"].members().emplace_back("runtime", "runtime/Other.so");
    bad(root, "duplicate");
    root = fg::Json::parse(sample);
    root.set("id", "unqualified");
    bad(root, "id");
    root.set("id", "studio.data");
    bad(root, "itself");
    root.set("id", "studio.meter");
    auto duplicate = root["dependencies"].items().front();
    root["dependencies"].push(duplicate);
    bad(root, "duplicate dependency");
    rejects([] { Manifest::parse(std::string(256 * 1024 + 1, ' ')); }, "256 KiB");
}

void resolution() {
    const Host host{{0,8,0}, 4, "linux", "arm64"};
    auto package = [](std::string id, std::string version, std::vector<Requirement> dependencies = {}) {
        auto m = Manifest::parse(sample);
        m.id = std::move(id);
        m.version = Version::parse(version);
        m.dependencies = std::move(dependencies);
        return Package{std::move(m), {}};
    };
    const auto range = VersionRange::parse("^1.0.0");
    const auto old = VersionRange::parse("1.0.0");
    Packages available{package("demo.a", "1.0.0"), package("demo.a", "1.3.0"),
                       package("demo.b", "2.0.0", {{"demo.a", old}}),
                       package("demo.c", "1.0.0", {{"demo.b", VersionRange::parse("^2.0.0")}})};
    check(resolve({}, available, host).empty(), "unused packages");
    Requirements wanted{{"demo.a", "^1.0.0", "1.0.0", false}};
    check(resolve(wanted, available, host).front().manifest.version == old.minimum, "prefer recorded version");
    wanted[0].resolved = "1.1.0";
    check(resolve(wanted, available, host).front().manifest.version == Version{1,3,0}, "fallback to newest");
    wanted.push_back({"demo.c", "1.0.0", {}, false});
    const auto selection = resolve(wanted, available, host);
    check(selection.size() == 3 && selection[0].manifest.version == old.minimum &&
          selection[1].manifest.id == "demo.b" && selection[2].manifest.id == "demo.c",
          "retry earlier versions and load dependencies first");
    wanted[0] = {"demo.a", "1.3.0", {}, false};
    rejects([&] { resolve(wanted, available, host); }, "Conflicting");
    wanted = {{"demo.c", "1.0.0", {}, false}};
    available[0].manifest.dependencies.push_back({"demo.c", range});
    rejects([&] { resolve(wanted, available, host); }, "cycle");
    available.erase(available.begin());
    rejects([&] { resolve(wanted, available, host); }, "demo.a");
    wanted = {{"demo.a", "^1.0.0", "1.3.0", true}};
    const auto merged = mergeRequirements(wanted, {{"demo.a", "1.2.0", "1.2.0", false}});
    check(merged.size() == 1 && !merged[0].inferred && merged[0].version == "1.2.0" &&
          merged[0].resolved == "1.2.0", "merge preserves explicit constraints");
    rejects([&] { mergeRequirements(wanted, {{"demo.a", "2.0.0", {}, false}}); }, "Conflicting");
    wanted[0].resolved = "2.0.0";
    rejects([&] { resolve(wanted, available, host); }, "outside");
}

void inference() {
    fg::Runtime runtime;
    auto& reg = runtime.registry();
    struct Sample {};
    reg.beginPluginSource("Meter");
    reg.registerClass<Sample>("Sample");
    reg.addFunction("Meter.Read", [] { return 42; });
    reg.endSource();
    const Packages active{{Manifest::parse(sample), {}}};
    fg::Script script;
    script.extensions.push_back({"studio.manual", "1.0.0", {}, false});
    script.variables.push_back({"Data", "map<string,array<Sample>>"});
    auto refresh = [&] { updateRequirements(script, reg, active); };
    refresh();
    check(script.extensions.size() == 2 && script.extensions.back().inferred &&
          script.extensions.back().resolved == "1.2.3", "nested container dependency");
    script.variables.clear();
    auto& graph = script.addEventGraph();
    graph.addNode("fn:Meter.Read");
    refresh();
    check(script.extensions.size() == 2, "node dependency");
    graph.nodes.clear();
    script.extensions.back().resolved = "1.2.0";
    updateRequirements(script, reg, active, {}, true);
    check(script.extensions.size() == 2 && script.extensions.back().resolved == "1.2.0",
          "editing without all providers must preserve recorded versions and inferred requirements");
    refresh();
    check(script.extensions.size() == 1 && script.extensions.front().id == "studio.manual",
          "only remove unused inferred requirements from known packages");
    updateRequirements(script, reg, active, {"studio.meter"});
    check(script.extensions.size() == 2, "embedded control dependency");
    script.extensions.back().inferred = false;
    refresh();
    check(script.extensions.size() == 2, "explicit requirements survive");
    rejects([&] { projectPackages(script, "relative/path"); }, "absolute");
}

#ifdef FG_TEST_BUNDLES
void bundles() {
    const auto dir = applicationPluginPath();
    auto defaults = applicationPackages(dir, {});
    check(defaults.size() == 2 && defaults[0].origin == PackageOrigin::Bundled &&
          defaults[1].origin == PackageOrigin::Bundled, "standard providers missing");
    fg::Runtime runtime;
    loadModules(runtime, defaults);
    auto& registry = runtime.registry();
    check(registry.findNode("fn:Graphics.Create Image") && registry.findNode("fn:FileSystem.File Name"),
          "legacy node identifiers changed");
    fg::Script script;
    auto& graph = script.addEventGraph();
    updateRequirements(script, registry, defaults);
    check(script.extensions.empty(), "bundle should not force a file format upgrade");
    graph.addNode("fn:FileSystem.File Name");
    updateRequirements(script, registry, defaults);
    check(script.extensions.size() == 1 && script.extensions.front().id == "flowgraph.filesystem" &&
          script.extensions.front().inferred, "FileSystem requirement");
    const auto restored = fg::Script::parse(script.toText());
    check(projectPackages(restored).size() == 1, "explicit resolution included an unused bundled provider");
    const auto host = projectPackages(restored, dir + "/flowgraph.filesystem");
    check(host.size() == 1 && host.front().manifest.id == "flowgraph.filesystem", "host-selected provider missing");
    rejects([&] { projectPackages(restored, ""); }, "flowgraph.filesystem");
    activate(runtime, restored, defaults);
    check(runtime.loadedPlugins().size() == 2, "provider registered twice");
    graph.addNode("fn:Graphics.Create Image");
    updateRequirements(script, registry, defaults);
    check(script.extensions.size() == 2 && script.extensions.back().id == "flowgraph.graphics", "Graphics requirement");
    script.extensions.back().version = "90.0.0";
    script.extensions.back().resolved.clear();
    rejects([&] { applicationPackages(dir, script); }, "flowgraph.graphics");
    const auto temp = fs::temp_directory_path() / ("flowgraph-bundles-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    check(fs::create_directory(temp), "create isolated app folder");
    for (const auto& p : defaults) {
        std::ofstream(temp / fs::path(p.manifest.runtime).filename()) << "old flat binary";
        const auto target = temp / p.manifest.id;
        fs::create_directories(target / "runtime");
        fs::copy_file(p.directory / "extension.json", target / "extension.json");
        fs::copy_file(p.directory / p.manifest.icon, target / p.manifest.icon);
        fs::copy_file(p.directory / p.manifest.runtime, target / p.manifest.runtime);
    }
    {
        fg::Runtime clean;
        std::vector<std::string> errors;
        loadApplicationPlugins(clean, temp.string(), bundledPackages(temp.string()), errors);
        check(errors.empty() && clean.loadedPlugins().size() == 2, "stale binaries should be ignored");
    }
    fs::remove_all(temp);
}
#endif

void staging() {
    // The files contain no native code. Inspection must never try to load them.
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir = fs::temp_directory_path() / ("flowgraph-extension-" + std::to_string(stamp));
    check(fs::create_directory(dir), "create a private staging directory");
    fs::create_directories(dir / "runtime");
    fs::create_directories(dir / "controls");
    std::ofstream(dir / "extension.json") << sample;
    std::ofstream(dir / "runtime/Meter.so") << "placeholder";
    std::ofstream(dir / "controls/MeterUI.so") << "placeholder";
    const auto form = dir / "controls/Meter.flowui";
    std::ofstream(form) << "{}";
    check(Manifest::inspect(dir).controls.size() == 1, "staged extension");
    fs::remove(form);
    rejects([&] { Manifest::inspect(dir); }, "Meter.flowui");
    fs::remove(dir / "controls/MeterUI.so");
    fs::remove(dir / "runtime/Meter.so");
    fs::remove(dir / "extension.json");
    fs::remove(dir / "controls");
    fs::remove(dir / "runtime");
    fs::remove(dir);
}
} // namespace

int main() {
    try {
        versions();
        manifests();
        resolution();
        inference();
        staging();
#ifdef FG_TEST_BUNDLES
        bundles();
#endif
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
