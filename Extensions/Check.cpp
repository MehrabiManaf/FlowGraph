// SPDX-License-Identifier: MIT
#include <FlowGraphExtensions/Manifest.hpp>
#include <FlowGraph/Json.hpp>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: fgext-check --host | <staged extension directory>\n";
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
        const auto manifest = fg::extensions::Manifest::inspect(argv[1]);
        if (auto error = manifest.incompatibility(host); !error.empty()) {
            std::cerr << error << '\n';
            return 1;
        }
        std::cout << manifest.id << ' ' << manifest.version.str() << " (" << manifest.platform << '-'
                  << manifest.architecture << ") metadata matches the host\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
