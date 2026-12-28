// SPDX-License-Identifier: MIT
#pragma once
#include <FlowGraphExtensions/Project.hpp>
#include <memory>

namespace fg::extensions {
// Discovery is read-only and never loads native code.
std::filesystem::path extensionHome();
std::filesystem::path installPath(const std::filesystem::path& root, const Manifest& manifest);
Packages installed(const std::filesystem::path& root, std::string* diagnostics = nullptr);
// The installer holds an exclusive lease through publication/removal. Runtimes
// hold shared leases until the corresponding libraries have been unloaded.
std::shared_ptr<void> packageLease(const std::filesystem::path& directory, bool exclusive);
} // namespace fg::extensions
