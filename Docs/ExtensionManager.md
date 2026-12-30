# Extension Manager

This feature is available in development builds after 0.8.0. FileSystem and Graphics still ship with the applications. Optional extensions are installed once per user and selected independently for each project.

## Browse and update

Open **File → Extensions** in a script or form. **Installed** and **Project** work offline. **Discover** and **Updates** use the [official signed catalog](ExtensionCatalog.md). The first catalog has no optional packages, so both lists are initially empty. FileSystem and Graphics appear under **Installed**.

- **Installed** lists local versions. Choose a version here to add, switch or remove a project requirement.
- **Project** lists manually added extensions, providers inferred from the project and their indirect dependencies. Select a row to see the version range, recorded version and resolution problems. **Show in Installed** takes you to the corresponding local build. Checking project dependencies does not contact the catalog.
- **Discover** offers the newest compatible release for each extension you do not have.
- **Updates** offers a release only when it is newer than your latest compatible installed version.

Selecting either online tab requests the signed catalog on first use. Choose **Refresh** to check again. Review the publisher, license, release notes, capabilities and dependencies. Clicking **Install…** or **Update…** shows the exact downloads and total size. Cancel is the default. After confirmation, Studio downloads the packages and checks all hashes before installing dependencies first. Closing the panel requests cancellation during download. Publication is atomic per package. A successful installation does not change the versions a project uses.

## Open a project with missing extensions

If a script or form needs unavailable packages, Studio keeps the current document or Project Browser open. Use **Check catalog…** in a configured build and review all required downloads before choosing **Install & Open**. Alternatively choose **Install from file…** for each trusted offline package and then **Retry open**. **Cancel** leaves the project file untouched. The command-line runners and unattended Studio launches report errors without downloading anything.

Choose **Open Anyway** to edit and save while a dependency is missing. Studio skips project package activation for this open. Other optional packages may also be unavailable. The editor retains the saved definitions, custom pins, defaults and connections of unknown nodes. A missing plugin control appears as a placeholder that keeps its source and properties. Existing version requirements survive saving, even if Studio cannot identify all their uses.

Run and both form preview commands stay disabled for that session. Open **File → Extensions → Project** to see the problem and install missing packages. Save any edits and reopen the project normally to resolve its dependencies and enable execution. Opening a different project uses its own requirements.

## Bundled extensions

FileSystem and Graphics appear in the manager as read-only entries. They use the same manifest and native ABI checks as optional extensions. The application installs one copy of each module and its translations under the following directories.

| ID | Relative to the application executable |
| --- | --- |
| `flowgraph.filesystem` | `plugins/flowgraph.filesystem/runtime/` |
| `flowgraph.graphics` | `plugins/flowgraph.graphics/runtime/` |

Each runtime directory sits beside its package's `extension.json`. Keep the complete `plugins` tree when copying an application. Update these extensions with FlowGraph. The offline installer reserves their IDs.

The standard applications enable both providers for existing scripts and forms, including projects without extension metadata. Their node names and plugin source names stay the same. Saving a project records the providers used by its nodes and types. A project that never uses them gains no requirements. Optional extensions can depend on their IDs using the same version ranges as other packages.

## Try Signal

1. Build the example using `cmake --build build/windows-release --config Release --target SignalPackage flowstudio flow flowgui`. Substitute your build directory. Enable tests, plugins and FlowGUI.
2. Open a script or form in FlowStudio and choose **File → Extensions**. Alternatively run `flowstudio --extensions` to manage installed packages without opening a project.
3. Choose **Install from file…** and select the `.fgext` in `FlowGUI/examples/SignalPlugin/package/Release` under the build directory. Check the package identity and SHA-256 against a trusted source before choosing **Install**. A local package can run native code with your permissions. The publisher name comes from the manifest and is unverified.
4. Open the generated `Level.flow` beside the archive. Run it to print `100`. Open [Panel.flowui](../FlowGUI/examples/SignalPlugin/Panel.flowui) from the source tree to try the embedded Meter control. Both examples already declare their dependency. Neither needs `FLOW_EXTENSION_PATH`.
5. In a new script or form, choose **File → Extensions**. Click Signal in the installed list or select it with the arrow keys. Choose **Add to project** and save the project. The script can use the runtime nodes. The form also gains the GUI nodes and a Meter under **Plugin controls** in the Palette.

## Change versions

Install another version from its file. The manager keeps both copies. Choose **Use this version** to pin a particular release in a project, then save and reopen it in a fresh workspace. Choose a previously installed version to roll back. An explicit selection uses the exact version. Projects can also declare [compatible ranges](ExtensionProjects.md).

**Remove from project** removes an explicit requirement when no nodes, types or controls still need it. Indirect dependencies continue to follow the manifests. Close the project to release native modules. **Uninstall…** removes that build from the local store. Close all processes using it first. Check other projects before uninstalling a version they may require.

## Storage and trust

| Platform | Default store |
| --- | --- |
| Windows | `%LOCALAPPDATA%\FlowGraph\Extensions` |
| Linux | `$XDG_DATA_HOME/FlowGraph/extensions` or `~/.local/share/FlowGraph/extensions` |
| macOS | `~/Library/Application Support/FlowGraph/Extensions` |

Use `FLOW_EXTENSION_HOME` to select an absolute store directory for a portable setup or isolated testing. Use the same environment for Studio and the runners. Choose a private, writable directory. Each build has a directory keyed by ID, version, platform, architecture and ABI. Small lock files coordinate running applications and the installer.

Studio reads the archive without loading native code, checks its [manifest](ExtensionManifest.md) and displays its SHA-256. On confirmation the installer checks that digest against the bytes it will extract. A digest alone cannot establish who produced the file. The [signed catalog](ExtensionCatalog.md) is available for testing with developer tools. Studio's **Install from file** still treats the publisher as unverified.

The installer accepts ZIP packages up to 512 MiB with at most 4096 entries, 512 MiB per extracted file and 1 GiB total. Paths use the manifest's portable naming rules and are limited to 240 bytes. It rejects links, special files, duplicate names, case collisions and conflicting file/directory names. It extracts regular files to a private staging directory in the store, checks the staged manifest and publishes the directory by rename. A failed install leaves existing versions intact.

The [miniz](https://github.com/richgel999/miniz) and [PicoSHA2](https://github.com/okdshin/PicoSHA2) dependencies are pinned for the Studio installer. The runners only need the local discovery and resolution library. They do not download packages or include the installer.
