// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraphExtensions/Manifest.hpp>
#include <FlowGraph/Script.hpp>
#include <set>

namespace fg {
class Runtime;
class Registry;
}

namespace fg::extensions {
enum class PackageOrigin { Staged, Installed, Bundled, Catalog };

struct Package {
    Manifest manifest;
    std::filesystem::path directory;
    PackageOrigin origin = PackageOrigin::Staged;
    bool provides(const std::string& source) const;
};

using Packages = std::vector<Package>;
using Requirements = std::vector<ExtensionRequirement>;

// Pure selection. The returned packages are in dependency-first order.
Packages resolve(const Requirements& requested, const Packages& available, const Host& host);
Requirements mergeRequirements(Requirements current, const Requirements& added);

// Only host-provided absolute staging directories are eligible for loading.
Packages projectPackages(const Script& script, const std::string& trustedPaths);
Packages projectPackages(const Script& script);
// Standard applications also provide trusted, read-only packages.
std::string applicationPluginPath();
bool bundledId(std::string_view id);
Packages bundledPackages(const std::string& pluginDirectory);
// The same local candidates used to open projects, including trusted development paths.
Packages applicationCandidates(const std::string& pluginDirectory);
Packages applicationPackages(const std::string& pluginDirectory, const Script& script);
void loadApplicationPlugins(Runtime& runtime, const std::string& pluginDirectory, const Packages& packages,
                            std::vector<std::string>& errors);
void loadModules(Runtime& runtime, const Packages& selected, bool gui = false);
// Keep previously loaded providers alive when opening another script or importing a form.
void activate(Runtime& runtime, const Script& script, Packages& active, bool includeGui = false);

// Supply provider IDs for non-script resources such as embedded form controls.
// An editor with incomplete providers can infer additions but cannot reliably
// decide that a recorded requirement is unused or has changed versions.
void updateRequirements(Script& script, const Registry& registry, const Packages& selected,
                        const std::set<std::string>& controlProviders = {}, bool preserveRecorded = false);
} // namespace fg::extensions
