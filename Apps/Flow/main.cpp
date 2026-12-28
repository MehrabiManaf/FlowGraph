// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
// flow: runs a FlowGraph script, like `python script.py`.
//
//   flow [options] script.flow [arguments...]
//
// The arguments after the script are passed to its Main event (Args: array<string>). Plugins are loaded from the
// directories listed in the FLOW_PLUGIN_PATH environment variable and from the `plugins` folder next to the program.
// Exit code: the code given to the Exit node, 0 when the script ends normally, 1 when it fails at run time and 2
// when it cannot be loaded (unreadable file, missing events / plugins, compile errors).
#include <FlowGraph/Runtime.hpp>
#include <FlowGraphExtensions/Project.hpp>

#include "FileIo.hpp"

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#if defined(_WIN32)
#define fg_putenv(k, v) _wputenv_s(file::path(k).c_str(), file::path(v).c_str())
#else
#include <unistd.h>
#define fg_putenv(k, v) setenv((k).c_str(), (v).c_str(), 1)
#endif

using namespace fg;
namespace fs = std::filesystem;

namespace {

fg::Instance* g_running = nullptr;
void onInterrupt(int) {
    if (g_running) g_running->requestAbort();       // an atomic flag: safe from a signal handler
}

void usage() {
    std::puts(
        "usage: flow [options] script.flow [arguments...]\n"
        "\n"
        "options:\n"
        "  --check               load and compile the script, but do not run it\n"
        "  --plugins DIR         load the plugins in DIR as well (may be repeated)\n"
        "  --no-plugins          disable automatic plugin loading and project extensions\n"
        "  --launch NAME         use the configuration NAME of script.flowlaunch (arguments, environment,\n"
        "                        working directory, plugin directories); command line arguments are appended\n"
        "  --reference [FILE]    write the reference of every node, event, class and enum flow offers (plugins\n"
        "                        included) as Markdown to FILE or to the standard output; no script is needed\n"
        "  --translations FILE   create or update the catalog FILE (<language>.json) that translates the nodes flow\n"
        "                        offers in an editor: new texts are added untranslated, removed ones dropped\n"
        "  --only PLUGIN         with --translations: only the texts of PLUGIN (its catalog, <PLUGIN>_<language>.json)\n"
        "  --version             print the version\n"
        "  --help                show this text\n"
        "  --                    end of options (the next word is the script)\n"
        "\n"
        "Plugins are also loaded from the directories in the FLOW_PLUGIN_PATH environment variable and from the\n"
        "'plugins' folder next to this program.");
}

int fail(const std::string& msg, int code = 2) {
    std::fprintf(stderr, "flow: %s\n", msg.c_str());
    return code;
}

} // namespace

int run(const std::vector<std::string>& argv) {
    const int argc = static_cast<int>(argv.size());
    std::string script, launchName;
    std::vector<std::string> scriptArgs, extraPlugins;
    bool checkOnly = false, launch = false, reference = false, defaultPlugins = true;
    std::string catalogFile, catalogSource;
    std::string referenceFile;
    int i = 1;
    for (; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--") { ++i; break; }
        if (a.size() < 2 || a[0] != '-') break;
        if (a == "--help" || a == "-h") { usage(); return 0; }
        if (a == "--version") { std::puts("flow " FG_VERSION); return 0; }
        if (a == "--check") checkOnly = true;
        else if (a == "--plugins" && i + 1 < argc) extraPlugins.push_back(argv[++i]);
        else if (a == "--no-plugins") defaultPlugins = false;
        else if (a == "--launch" && i + 1 < argc) { launch = true; launchName = argv[++i]; }
        else if (a == "--reference") {
            reference = true;
            if (i + 1 < argc && !argv[i + 1].starts_with('-')) referenceFile = argv[++i];
        }
        else if (a == "--translations" && i + 1 < argc) catalogFile = argv[++i];
        else if (a == "--only" && i + 1 < argc) catalogSource = argv[++i];
        else return fail("unknown option '" + a + "' (see flow --help)");
    }
    // the registry of the standard applications, with the plugins flow would load (for --reference and --translations)
    auto standardRuntime = [&](Runtime& rt) {
        standard::registerStandardApp(rt.registry());
        std::vector<std::string> errors;
        if (defaultPlugins) rt.loadPluginsFromEnvironment("FLOW_PLUGIN_PATH", &errors);
        fs::path self = fs::absolute(file::path(argv[0]));
        if (defaultPlugins && fs::exists(self.parent_path() / "plugins")) rt.loadPluginsFrom(file::utf8(self.parent_path() / "plugins"), &errors);
        for (auto& d : extraPlugins) rt.loadPluginsFrom(d, &errors);
        for (auto& e : errors) std::fprintf(stderr, "flow: warning: %s\n", e.c_str());
    };
    if (!catalogFile.empty()) {
        Runtime rt;
        standardRuntime(rt);
        std::string existing, language = file::utf8(file::path(catalogFile).stem());     // "fa.json" translates to "fa"
        // --only: the standard nodes and that plugin, no other one (what its catalog shares with the standard nodes' catalog - In,
        // Then... - is left out of it, and other plugins must not change that)
        Runtime alone;
        Runtime* catalogRuntime = &rt;
        if (!catalogSource.empty()) {
            const auto& loaded = rt.loadedPlugins();
            auto it = std::find(loaded.begin(), loaded.end(), catalogSource);
            if (it == loaded.end()) return fail("no plugin '" + catalogSource + "' was loaded (see --plugins)");
            standard::registerStandardApp(alone.registry());
            std::string error;
            if (!alone.loadPlugin(rt.loadedPluginFiles()[size_t(it - loaded.begin())], &error)) return fail(error);
            catalogRuntime = &alone;
            if (language.rfind(catalogSource + "_", 0) == 0) language = language.substr(catalogSource.size() + 1);   // "FileSystem_fa"
        }
        if (std::ifstream in(file::path(catalogFile), std::ios::binary); in) {
            std::stringstream ss;
            ss << in.rdbuf();
            existing = ss.str();
        }
        CatalogReport report;
        std::string text;
        try {
            text = updateCatalog(catalogRuntime->registry(), existing, language, &report, catalogSource);
        } catch (const std::exception& e) {
            return fail("cannot read '" + catalogFile + "': " + e.what());
        }
        std::ofstream out(file::path(catalogFile), std::ios::binary | std::ios::trunc);
        out << text;
        if (!out) return fail("cannot write '" + catalogFile + "'");
        std::printf("%s: %zu texts, %zu translated, %zu new, %zu outdated, %zu removed\n", catalogFile.c_str(), report.texts, report.translated,
                    report.added, report.outdated, report.removed);
        for (auto& k : report.outdatedKeys) std::printf("  outdated (its English text changed): %s\n", k.c_str());
        return 0;
    }
    if (reference) {
        Runtime rt;
        standardRuntime(rt);
        ReferenceOptions ro;
        ro.title = "FlowGraph node reference";
        ro.intro = "Everything a script of the standard applications (`flow`, `flowstudio`) can use: the built-in nodes, the nodes of the "
                   "functions and classes the application reflects, and its events. Generated by `flow --reference`" +
                   std::string(rt.loadedPlugins().empty() ? "" : " with the plugins loaded") + ".";
        const std::string text = nodeReferenceMarkdown(rt.registry(), ro);
        if (referenceFile.empty()) {
            std::fwrite(text.data(), 1, text.size(), stdout);
            return 0;
        }
        std::ofstream out(file::path(referenceFile), std::ios::binary | std::ios::trunc);
        out << text;
        if (!out) return fail("cannot write '" + referenceFile + "'");
        return 0;
    }
    if (i >= argc) {
        usage();
        return 2;
    }
    script = argv[i++];
    for (; i < argc; ++i) scriptArgs.push_back(argv[i]);

    Runtime rt;
    standard::registerStandardApp(rt.registry());

    // launch configuration
    standard::LaunchConfig cfg;
    fs::path scriptDir = fs::absolute(file::path(script)).parent_path();
    if (launch) {
        std::string lf = standard::LaunchFile::pathFor(script);
        if (!fs::exists(file::path(lf))) return fail("there is no launch file '" + lf + "'");
        try {
            auto file = standard::LaunchFile::load(lf);
            const standard::LaunchConfig* found = file.find(launchName);
            if (!found) return fail("'" + lf + "' has no configuration named '" + launchName + "'");
            cfg = *found;
        } catch (const std::exception& e) {
            return fail("cannot read '" + lf + "': " + e.what());
        }
        for (auto& p : cfg.pluginPaths) extraPlugins.push_back(file::utf8(scriptDir / file::path(p)));
    }

    // plugins
    std::vector<std::string> errors;
    if (defaultPlugins) rt.loadPluginsFromEnvironment("FLOW_PLUGIN_PATH", &errors);
    fs::path self = fs::absolute(file::path(argv[0]));
    if (defaultPlugins && fs::exists(self.parent_path() / "plugins")) rt.loadPluginsFrom(file::utf8(self.parent_path() / "plugins"), &errors);
    for (auto& d : extraPlugins) {
        if (!fs::exists(file::path(d))) { errors.push_back("plugin directory '" + d + "' does not exist"); continue; }
        rt.loadPluginsFrom(d, &errors);
    }
    for (auto& e : errors) std::fprintf(stderr, "flow: warning: %s\n", e.c_str());

    // load: readable, and made for this application
    Runtime::LoadedScript loaded;
    try {
        loaded.script = Script::load(script);
        if (!loaded.script.extensions.empty()) {
            if (!defaultPlugins) return fail("project requires extensions but --no-plugins is active");
            extensions::loadModules(rt, extensions::projectPackages(loaded.script));
        }
        loaded.report = checkCompatibility(loaded.script, rt.registry());
    } catch (const std::exception& e) {
        return fail("cannot load '" + script + "': " + e.what());
    }
    if (!loaded.ok()) return fail("cannot load '" + script + "': " + loaded.explanation());
    auto program = rt.compile(loaded.script);
    bool errorsFound = false;
    for (auto& d : program->diagnostics) {
        bool err = d.severity == Diagnostic::Severity::Error;
        errorsFound |= err;
        std::fprintf(stderr, "%s: %s: [%s #%d] %s\n", script.c_str(), err ? "error" : "warning", d.graph.c_str(), d.node, d.message.c_str());
    }
    if (errorsFound) return 2;
    if (!program->events.count(standard::kMainEvent)) return fail("'" + script + "' has no Main event, so it cannot be run");
    if (checkOnly) {
        std::printf("%s: ok\n", script.c_str());
        return 0;
    }

    // environment of the run
    for (auto& [k, v] : cfg.env) fg_putenv(k, v);
    if (!cfg.cwd.empty()) {
        std::error_code ec;
        fs::current_path(scriptDir / file::path(cfg.cwd), ec);
        if (ec) return fail("cannot change to the working directory '" + cfg.cwd + "': " + ec.message());
    }
    std::vector<std::string> args = cfg.args;
    args.insert(args.end(), scriptArgs.begin(), scriptArgs.end());

    Instance inst(program);
    inst.setStepLimit(0);                       // no limit: a long running script is not a runaway loop
    g_running = &inst;
    std::signal(SIGINT, onInterrupt);
    auto outcome = standard::runMain(inst, args);
    g_running = nullptr;
    return outcome.exitCode;
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    std::vector<std::string> args;
    args.reserve(argc);
    for (int i = 0; i < argc; ++i)
        args.push_back(file::utf8(fs::path(argv[i])));
    return run(args);
}
#else
int main(int argc, char** argv) {
    return run(std::vector<std::string>(argv, argv + argc));
}
#endif
