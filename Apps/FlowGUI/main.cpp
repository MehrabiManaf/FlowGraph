// SPDX-License-Identifier: GPL-3.0-only
#include "Form.hpp"
#include <FlowGraphExtensions/Project.hpp>

#include <GLWidgets/Widgets/Application.hpp>
#include <algorithm>
#include <filesystem>
#include <iostream>

namespace {
namespace fs = std::filesystem;

int run(const std::vector<std::string>& args, const std::string& plugins) {
    if (args == std::vector<std::string>{"--version"}) {
        std::cout << "flowgui " << FG_VERSION << '\n';
        return 0;
    }
    constexpr auto usage = "Usage: flowgui FORM.flowui\n       flowgui --check FORM.flowui\n";
    if (args.empty() || args == std::vector<std::string>{"--help"}) {
        std::cout << usage;
        return 0;
    }
    if (args.size() == 2 && args[0] == "--check") {
        flowgui::checkProject(flowgui::FormProject::load(args[1], flowgui::standardControls()), args[1], plugins);
        return 0;
    }
    int frames = -1;
    if (args.size() == 3 && args[1] == "--frames") frames = std::max(1, std::stoi(args[2]));
    else if (args.size() != 1 || args[0].starts_with("--")) throw std::runtime_error(usage);

    int scriptExitCode = 0;
    glw::Application app;
    flowgui::openFormWindow(app, args[0], plugins, [&scriptExitCode](int code) { scriptExitCode = code; });
    const int status = app.run(frames);
    return status != 0 ? status : scriptExitCode;
}

template<class Character>
int entry(int argc, Character** argv) {
    try {
        std::vector<std::string> args;
        for (int i = 1; i < argc; ++i) {
            const auto path = fs::path(argv[i]).u8string();
            args.emplace_back(path.begin(), path.end());
        }
        return run(args, fg::extensions::applicationPluginPath());
    } catch (const std::exception& e) {
        std::cerr << "flowgui: " << e.what() << '\n';
        return 1;
    }
}
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) { return entry(argc, argv); }
#else
int main(int argc, char** argv) { return entry(argc, argv); }
#endif
