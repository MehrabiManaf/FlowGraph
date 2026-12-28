# Offline Extension Manager

This feature is available in development builds after 0.8.0. FileSystem and Graphics still ship with the applications. Optional extensions are installed once per user and selected independently for each project.

## Try Signal

1. Build the example using `cmake --build build/windows-release --config Release --target SignalPackage flowstudio flow flowgui`. Substitute your build directory. Enable tests, plugins and FlowGUI.
2. Start FlowStudio and choose **Extensions** in the Project Browser. Alternatively run `flowstudio --extensions`.
3. Choose **Install from file…** and select the `.fgext` in `FlowGUI/examples/SignalPlugin/package/Release` under the build directory. Check the package identity and SHA-256 against a trusted source before choosing **Install**. A local package can run native code with your permissions. The publisher name comes from the manifest and is unverified.
4. Open the generated `Level.flow` beside the archive. Run it to print `100`. Open [Panel.flowui](../FlowGUI/examples/SignalPlugin/Panel.flowui) from the source tree to try the embedded Meter control. Both examples already declare their dependency. Neither needs `FLOW_EXTENSION_PATH`.
5. In a new script or form, choose **File → Extensions**, select Signal and choose **Add to project**. Save the project. The script can use the runtime nodes. The form also gains the GUI nodes and a Meter under **Plugin controls** in the Palette.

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

Studio reads the archive without loading native code, checks its [manifest](ExtensionManifest.md) and displays its SHA-256. On confirmation the installer checks that digest against the bytes it will extract. A digest alone cannot establish who produced the file. Signed catalog verification and online downloads are planned separately.

The installer accepts ZIP packages up to 512 MiB with at most 4096 entries, 512 MiB per extracted file and 1 GiB total. Paths use the manifest's portable naming rules and are limited to 240 bytes. It rejects links, special files, duplicate names, case collisions and conflicting file/directory names. It extracts regular files to a private staging directory in the store, checks the staged manifest and publishes the directory by rename. A failed install leaves existing versions intact.

The [miniz](https://github.com/richgel999/miniz) and [PicoSHA2](https://github.com/okdshin/PicoSHA2) dependencies are pinned for the Studio installer. The runners only need the local discovery and resolution library. They do not download packages or include the installer.
