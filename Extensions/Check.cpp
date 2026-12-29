// SPDX-License-Identifier: MIT
#include <FlowGraphExtensions/PackageEntries.hpp>
#include <FlowGraphExtensions/Project.hpp>
#include <FlowGraph/Json.hpp>
#include <iostream>

int main(int argc, char** argv) {
    const bool package = argc == 3 && std::string_view(argv[1]) == "--package-files";
    if (argc != 2 && !package) {
        std::cerr << "Usage: fgext-check --host | <directory> | --package-files <directory> < file-list\n";
        return 2;
    }
    try {
        const auto host = fg::extensions::Host::current();
        if (std::string_view(argv[1]) == "--host") {
            auto json = fg::Json::object();
            json.set("flowgraph", host.flowgraph.str());
            json.set("pluginAbi", host.pluginAbi);
            json.set("platform", host.platform);
            json.set("architecture", host.architecture);
            std::cout << json.dump() << '\n';
            return 0;
        }
        const std::filesystem::path root(argv[argc - 1]);
        const auto manifest = fg::extensions::Manifest::inspect(root);
        if (auto error = manifest.incompatibility(host); !error.empty()) {
            std::cerr << error << '\n';
            return 1;
        }
        if (package) {
            if (fg::extensions::bundledId(manifest.id)) throw std::runtime_error("Reserved bundled extension ID.");
            // Read the exact ZIP input list, including case, independently of the host file system.
            fg::extensions::PackageEntries entries;
            std::set<std::string> required{"extension.json", manifest.runtime};
            if (!manifest.gui.empty()) required.insert(manifest.gui);
            if (!manifest.icon.empty()) required.insert(manifest.icon);
            required.insert(manifest.controls.begin(), manifest.controls.end());
            for (std::string name; std::getline(std::cin, name);) {
                fg::extensions::validatePackagePath(name);
                entries.add(name, false, std::filesystem::file_size(root / name));
                required.erase(name);
            }
            if (!required.empty()) throw std::runtime_error("Missing package file: " + *required.begin());
        }
        std::cout << manifest.id << ' ' << manifest.version.str() << " (" << manifest.platform << '-'
                  << manifest.architecture << ") metadata matches the host\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
