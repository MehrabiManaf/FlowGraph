// SPDX-License-Identifier: MIT
#include "Catalog.hpp"
#include "Install.hpp"
#include "Online.hpp"
#include <FlowGraph/Json.hpp>
#include <FlowGraph/Runtime.hpp>
#include <optional/monocypher-ed25519.h>
#include <array>
#include <chrono>
#include <fstream>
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

void online(const fs::path& dir, const fs::path& zip, const TestSigner& signer, const std::string& text) {
    const auto root = dir / ("online-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    check(!fs::exists(root), "Test store exists");
    std::ifstream stream(zip, std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    auto response = text;
    auto archive = bytes;
    int transfers = 0;
    bool corrupt = false;
    const Fetch fetch = [&](const std::string& url, std::stop_token, const Chunk& sink) {
        if (url.ends_with("/catalog.sig")) {
            auto signature = signer.sign(response);
            if (corrupt) signature[0] ^= 1;
            sink({reinterpret_cast<const char*>(signature.data()), signature.size()});
        } else if (url.ends_with("/catalog.json")) {
            sink(response);
        } else {
            check(url.starts_with("https://github.com/Example/Signal/releases/download/v1.0.0/"), "Unexpected URL");
            ++transfers;
            for (std::size_t i = 0; i < archive.size(); i += 777)
                sink(std::string_view(archive).substr(i, 777));
        }
    };
    const CatalogClient client(root, {signer.key.begin(), signer.key.end()}, fetch);
    rejects([&] { CatalogClient(root, {}, fetch).refresh(); }, "trusted catalog key");
    corrupt = true;
    rejects([&] { client.refresh(); }, "signature");
    corrupt = false;
    check(!fs::exists(root), "Unverified catalog modified store");
    const auto host = Host::current();
    response = Catalog::prepare(R"({"schemaVersion":1,"sequence":1,"expires":4102444800,"releases":[]})", dir);
    const auto initial = client.refresh();
    check(initial.sequence() == 1 && initial.offers({}, host, false).empty() &&
          initial.offers({}, host, true).empty() && transfers == 0, "Empty initial catalog");
    const auto first = response;
    response = text;
    const auto catalog = client.refresh();
    response = first;
    rejects([&] { client.refresh(); }, "Outdated");
    response = text;
    const auto plan = catalog.downloads({{"flowgraph.signal", "1.0.0", ""}}, {}, host);
    check(catalog.offers({}, host, false) == plan && catalog.offers({}, host, true).empty(), "Discover offers");
    auto doc = Json::parse(text);
    doc.set("sequence", 6);
    response = doc.dump();
    rejects([&] { client.refresh(); }, "Outdated");
    response = text + " ";
    rejects([&] { client.refresh(); }, "conflicting");
    response = text;
    check(client.refresh().sequence() == 7 && transfers == 0, "Refresh downloaded native code");
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { client.installApproved(catalog, plan, stop.get_token()); }, "cancelled");
    check(!transfers, "Cancelled request downloaded a package");
    std::stop_source interrupted;
    const CatalogClient cancellable(root, {signer.key.begin(), signer.key.end()},
        [&](const std::string&, std::stop_token, const Chunk& sink) {
            sink(std::string_view(bytes).substr(0, 32));
            interrupted.request_stop();
            sink(std::string_view(bytes).substr(32));
        });
    rejects([&] { cancellable.installApproved(catalog, plan, interrupted.get_token()); }, "cancelled");
    check(installed(root).empty(), "Cancelled transfer installed a package");
    archive.pop_back();
    rejects([&] { client.installApproved(catalog, plan); }, "Incomplete");
    archive = bytes + " ";
    rejects([&] { client.installApproved(catalog, plan); }, "expected size");
    archive = bytes;
    archive.back() ^= 1;
    rejects([&] { client.installApproved(catalog, plan); }, "SHA-256");
    rejects([&] { auditAssets(catalog, root, fetch); }, "SHA-256");
    archive = bytes;
    auditAssets(catalog, root, fetch);
    check(installed(root).empty(), "Rejected download was installed");
    for (const auto& file : fs::directory_iterator(root))
        check(!file.is_directory(), "Left a temporary download directory");
    const auto packages = client.installApproved(catalog, plan);
    check(packages.size() == 1 && installed(root).size() == 1, "Signed download failed");
    check(catalog.offers(packages, host, false).empty() && catalog.offers(packages, host, true).empty(),
          "Offered installed build");
    doc.set("sequence", 8);
    doc["releases"].items().front()["manifest"].set("version", "1.1.0");
    response = doc.dump();
    const auto updated = client.refresh();
    check(updated.offers(packages, host, true) == plan && updated.offers(packages, host, false).empty(),
          "Expected one update");
    rejects([&] { client.installApproved(catalog, plan); }, "catalog changed");
    uninstall(packages.front(), root);
    fs::remove_all(root);
}
}

int main(int argc, char** argv) {
    try {
        check(argc == 2, "Expected Signal package directory");
        // Opt in manually. The automated suite never contacts the network.
        if (std::string_view(argv[1]) == "--official-smoke") {
            const auto client = CatalogClient::official();
            const auto catalog = client.refresh();
            const auto host = Host::current();
            const auto local = installed(extensionHome());
            std::cout << "Verified official catalog " << catalog.sequence()
                      << ", releases: " << catalog.releases().size()
                      << ", Discover: " << catalog.offers(local, host, false).size()
                      << ", Updates: " << catalog.offers(local, host, true).size() << '\n';
            return 0;
        }
        if (std::string_view(argv[1]) == "--https-smoke") {
            std::size_t bytes = 0;
            fetchHttps("https://github.com/", {}, [&](std::string_view chunk) { bytes += chunk.size(); });
            check(bytes > 0, "Empty HTTPS response");
            std::cout << "Received " << bytes << " bytes over HTTPS\n";
            return 0;
        }
        rejects([] { fetchHttps("http://github.com/", {}, {}); }, "origin");
        rejects([] { fetchHttps("https://github.com.example/", {}, {}); }, "origin");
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
        online(dir, zip, signer, text);
        const auto signature = signer.sign(text);
        const auto catalog = Catalog::verify(text, signature, signer.key, 7);
        check(catalog.sequence() == 7 && catalog.releases().size() == 1, "Wrong catalog");
        const auto& item = catalog.releases().front();
        auditAssets(catalog, dir);
        recipe["releases"].items().front().set("sha256", item.sha256);
        check(Catalog::prepare(recipe.dump(), dir) == text, "Pinned hash changed the catalog");
        recipe["releases"].items().front().set("sha256", std::string(64, '0'));
        rejects([&] { Catalog::prepare(recipe.dump(), dir); }, "recipe SHA-256");
        rejects([&] { catalog.checkPrevious(text, signature, signer.key); }, "sequence must increase");
        auto renewal = Json::parse(text);
        renewal.set("sequence", 8);
        const auto next = signer.verified(renewal);
        next.checkPrevious(text, signature, signer.key);
        rejects([&] { next.checkPrevious(text + " ", signature, signer.key); }, "signature");
        auto old = Json::parse(text);
        old.set("expires", 1);
        const auto expired = old.dump();
        next.checkPrevious(expired, signer.sign(expired), signer.key);
        rejects([&] { signer.verified(old); }, "expired");
        auto& replacement = renewal["releases"].items().front();
        replacement.set("sha256", std::string(64, '0'));
        rejects([&] { signer.verified(renewal).checkPrevious(text, signature, signer.key); }, "published build");
        replacement["manifest"].set("version", "1.0.1");
        rejects([&] { signer.verified(renewal).checkPrevious(text, signature, signer.key); }, "published asset");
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
        rejects([&] { auditAssets(signer.verified(doc), dir); }, "manifest differs");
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
