// SPDX-License-Identifier: MIT
#include "Catalog.hpp"
#include "Install.hpp"
#include <FlowGraph/Json.hpp>
#include <FlowGraph/Runtime.hpp>
#include <optional/monocypher-ed25519.h>
#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace fg::extensions;
using fg::Json;
namespace {
void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
template<class Action>
void rejects(Action action, std::string_view message) {
    try { action(); }
    catch (const std::exception& e) {
        if (std::string_view(e.what()).find(message) != message.npos) return;
        throw;
    }
    throw std::runtime_error("Expected rejection: " + std::string(message));
}

struct TestSigner {
    std::array<std::uint8_t, 64> secret{};
    std::array<std::uint8_t, 32> key{};
    TestSigner() {
        std::array<std::uint8_t, 32> seed{1, 2, 3};
        crypto_ed25519_key_pair(secret.data(), key.data(), seed.data());
    }
    auto sign(const std::string& json) const {
        std::array<std::uint8_t, 64> out{};
        crypto_ed25519_sign(out.data(), secret.data(), reinterpret_cast<const std::uint8_t*>(json.data()), json.size());
        return out;
    }
    Catalog verified(const Json& document) const {
        const auto text = document.dump();
        return Catalog::verify(text, sign(text), key);
    }
};
}

int main(int argc, char** argv) {
    try {
        check(argc == 2, "Expected Signal package directory");
        const fs::path dir(argv[1]);
        const auto host = Host::current();
        const auto file = "Signal-1.0.0-" + host.platform + "-" + host.architecture + ".fgext";
        const auto zip = dir / file;
        auto recipe = Json::parse(R"({
            "schemaVersion":1, "sequence":7, "expires":4102444800,
            "releases":[{"repository":"Example/Signal","tag":"v1.0.0","license":"MIT","notes":"First build"}]
        })");
        recipe["releases"].items().front().set("asset", file);
        const auto text = Catalog::prepare(recipe.dump(), dir);
        const TestSigner signer;
        const auto signature = signer.sign(text);
        const auto catalog = Catalog::verify(text, signature, signer.key, 7);
        check(catalog.sequence() == 7 && catalog.releases().size() == 1, "Wrong catalog");
        const auto& item = catalog.releases().front();
        check(item.url == "https://github.com/Example/Signal/releases/download/v1.0.0/" + file &&
              item.license == "MIT" && item.bytes == fs::file_size(zip), "Wrong artifact");
        rejects([&] { Catalog::verify(text + " ", signature, signer.key); }, "signature");
        rejects([&] { Catalog::verify("invalid JSON", signature, signer.key); }, "signature");
        rejects([&] { Catalog::verify(text, signature, signer.key, 8); }, "older");
        rejects([&] { Catalog::verify(text, signature, {}); }, "public key");
        auto wrong = signer.key;
        wrong[0] ^= 1;
        rejects([&] { Catalog::verify(text, signature, wrong); }, "signature");
        auto doc = Json::parse(text);
        doc.set("expires", 1);
        rejects([&] { signer.verified(doc); }, "expired");
        doc = Json::parse(text);
        auto& releases = doc["releases"].items();
        const auto original = releases.front();
        releases.push_back(original);
        rejects([&] { signer.verified(doc); }, "duplicate build");
        releases.pop_back();
        auto& entry = releases.front();
        entry.set("asset", "../other.fgext");
        rejects([&] { signer.verified(doc); }, "path");
        entry = original;
        entry["manifest"].set("id", "flowgraph.graphics");
        rejects([&] { signer.verified(doc); }, "reserved");

        const Requirements req{{"flowgraph.signal", "^1.0.0", "1.0.0"}};
        using Plan = std::vector<std::size_t>;
        check(catalog.downloads(req, {}, host) == Plan{0}, "Missing download");
        auto other = host;
        ++other.pluginAbi;
        rejects([&] { catalog.downloads(req, {}, other); }, "Missing compatible");
        fg::Runtime runtime;
        rejects([&] { loadModules(runtime, {{item.manifest, {}, PackageOrigin::Catalog}}); }, "must be installed");

        const auto root = dir / ("catalog-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        check(!fs::exists(root), "Test store exists");
        const auto refuse = [&](const char* reason) {
            rejects([&] { signer.verified(doc).installApproved(0, zip, root); }, reason);
            check(!fs::exists(root), "Rejected archive modified the store");
        };
        entry = original;
        entry.set("bytes", item.bytes + 1);
        refuse("size mismatch");
        entry = original;
        entry.set("sha256", std::string(64, '0'));
        refuse("SHA-256");
        entry = original;
        entry["manifest"].set("publisher", "Different publisher");
        refuse("manifest differs");
        const auto installedPackage = catalog.installApproved(0, zip, root);
        check(catalog.downloads(req, installed(root), host).empty(), "Downloading an installed version");
        entry = original;
        entry["manifest"].set("version", "1.1.0");
        const auto update = signer.verified(doc);
        check(update.downloads({{"flowgraph.signal", "^1.0.0", ""}}, {installedPackage}, host).empty(),
              "Unrequested upgrade");
        check(update.downloads({{"flowgraph.signal", "^1.0.0", "1.1.0"}}, {installedPackage}, host) == Plan{0},
              "Ignored recorded version");
        entry["manifest"].set("dependencies", Json::parse(R"([{"id":"flowgraph.signalbase","version":"1.0.0"}])"));
        auto base = original;
        base.set("asset", "Base.fgext");
        base["manifest"].set("id", "flowgraph.signalbase");
        releases.push_back(std::move(base));
        check(signer.verified(doc).downloads({{"flowgraph.signal", "1.1.0", ""}}, {}, host) == Plan{1, 0},
              "Transitive dependencies must precede their users");
        check(runtime.loadedPlugins().empty(), "Planning loaded native code");
        uninstall(installedPackage, root);
        fs::remove_all(root);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
