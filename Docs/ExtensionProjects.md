# Project dependencies

Scripts and forms share one list of direct requirements. A `.flow` stores it at the top level. A `.flowui` stores it in the application's `logic` object, shared by all forms. Script format 3 adds the following optional array.

~~~json
{
  "format": "flowgraph",
  "version": 3,
  "extensions": [
    {"id": "flowgraph.signal", "version": "^1.0.0", "resolved": "1.0.0"}
  ],
  "graphs": []
}
~~~

Standard applications also make [bundled providers](ExtensionManager.md#bundled-extensions) available to existing projects and to other packages. The outer form format stays unchanged. Scripts without requirements still save as version 1 or 2. Old plugin directories and the form's legacy `requiredPlugins` remain available.

## Opening and saving

- Each ID is unique. Use a [supported version range](ExtensionManifest.md#versions). The optional `resolved` version must satisfy the range. The resolver prefers that version when available, then tries compatible alternatives from newest to oldest. Use an exact range to require a specific build.
- Each manifest supplies its own dependencies. The resolver intersects their constraints, revisits earlier choices if needed and returns one compatible version per ID in dependency order. Missing versions, duplicate candidates, conflicts and cycles produce errors. Search is bounded to 256 IDs and 10,000 attempts.
- FlowStudio keeps explicit requirements even if the graph does not reference them. On save it updates the recorded versions of active providers and tracks inferred dependencies with `"inferred": true`. Sources include nodes, variables, nested container types, struct fields, function signatures, custom pins and embedded plugin controls across forms. Removing the last use removes an inferred requirement for a known provider. Importing a form intersects project constraints before adding the imported forms.
- A script loads the declared runtime modules. Forms also load declared GUI companions and expose packaged controls such as `plugin:flowgraph.signal/Meter.flowui`. The companion loads after form nodes are available. Native modules live for the lifetime of their runtime. Restart the editor to replace a loaded module.
- In Studio, [Open Anyway](ExtensionManager.md#open-a-project-with-missing-extensions) lets you edit when resolution fails. Saving in this mode can add newly inferred providers but preserves existing requirements and their recorded versions. The runners always require successful resolution.

## Trying a local build

For normal use, install the archive with the [offline Extension Manager](ExtensionManager.md). For development, you can also set `FLOW_EXTENSION_PATH` to absolute paths of **trusted, unpacked package directories**, each containing an `extension.json`. Separate entries with a semicolon on Windows or a colon on Unix. Avoid listing a second copy of an installed ID and version. The applications skip this lookup for projects with no requirements. The project supplies IDs and versions only. Packages contain native code and run with your account's permissions. Manifest checks do not authenticate publishers.

With tests, plugins and FlowGUI enabled, run these PowerShell commands from the repository root. Substitute your Release build directory.

~~~powershell
$build = "build/windows-release"
cmake --build $build --config Release --target SignalPackage flow flowgui
$package = "$build/FlowGUI/examples/SignalPlugin/package/Release"
$env:FLOW_EXTENSION_PATH = (Resolve-Path "$package/Signal").Path
& "$build/bin/flow.exe" "$package/Level.flow"
& "$build/bin/flowgui.exe" --check FlowGUI/examples/SignalPlugin/Panel.flowui
~~~

The script prints `100`. The second command checks the host form and its embedded Meter, whose graph uses both native modules. Omit `--check` to open the form. Open the same files in FlowStudio from this environment. The CLI option `flow --no-plugins` blocks projects that require extensions.

Embedded applications retain control of loading. The in-tree `FlowGraph::Extensions` target offers `projectPackages(script, trustedPaths)` and `loadModules(runtime, packages)`. This overload uses only the directories the host supplies. Include the unpacked FileSystem or Graphics directory in that list if the project requires it. Loading a script through Core alone never activates a package.
