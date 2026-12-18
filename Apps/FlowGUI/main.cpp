// SPDX-License-Identifier: GPL-3.0-only
#include "Form.hpp"

#include <GLWidgets/Widgets/Application.hpp>
#include <algorithm>
#include <filesystem>
#include <iostream>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace {
namespace fs = std::filesystem;

fs::path executable(const fs::path& invoked) {
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    const auto size = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (size && size < buffer.size()) {
        buffer.resize(size);
        return buffer;
    }
#elif defined(__linux__)
    std::error_code error;
    auto path = fs::read_symlink("/proc/self/exe", error);
    if (!error) return path;
#endif
    return fs::absolute(invoked);
}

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
        const auto plugins = (executable(argv[0]).parent_path() / "plugins").u8string();
        return run(args, {plugins.begin(), plugins.end()});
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
