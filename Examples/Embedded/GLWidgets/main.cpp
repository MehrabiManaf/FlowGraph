// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: GPL-3.0-only
#include "MessageTables.hpp"
#include <FlowGraph/Translations.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>

int main(int argc, char** argv) {
    try {
        fg::Runtime runtime;
        msgapp::registerMessageTypes(runtime.registry());
        std::string script, screenshot;
        for (int i = 1; i < argc; ++i) {
            const std::string option = argv[i];
            if (option == "--selftest") return msgapp::testMessageTables(runtime);
            if (i + 1 == argc) throw std::runtime_error("Missing argument for " + option);
            const std::string value = argv[++i];
            if (option == "--load") script = value;
            else if (option == "--screenshot") screenshot = value;
            else if (option == "--write-samples") {
                std::filesystem::create_directories(std::filesystem::path(std::u8string(value.begin(), value.end())));
                msgapp::makeListScript().save(value + "/list.flow");
                msgapp::makeCounterScript().save(value + "/counter.flow");
                return 0;
            } else if (option == "--translations") {
                const auto path = std::filesystem::path(std::u8string(value.begin(), value.end()));
                std::ifstream in(path, std::ios::binary);
                const std::string existing{std::istreambuf_iterator<char>(in), {}};
                in.close();
                auto language = path.stem().string();
                if (language.starts_with("messages_")) language.erase(0, 9);
                const std::string catalog = fg::updateCatalog(runtime.registry(), existing, language, nullptr, "messages");
                std::ofstream out(path, std::ios::binary);
                out << catalog;
                out.close();
                return out ? 0 : 1;
            } else throw std::runtime_error("Unknown option " + option);
        }
        glw::Application app;
        return msgapp::showMessageTables(app, runtime, script, screenshot);
    } catch (const std::exception& e) {
        std::cerr << "embedded_example_gl: " << e.what() << '\n';
        return 1;
    }
}
