# Extension packages, schema 1

An `.fgext` is a ZIP archive with one `extension.json` at the root. Publish one artifact per extension version and native target. For example, `Signal-1.0.0-windows-x64.fgext` contains the following entries.

~~~text
extension.json
icon.svg
runtime/Signal.dll
controls/SignalUI.dll
controls/Meter.flowui
~~~

Use the same stable ID on all platforms. File names identify package contents, while project requirements refer to IDs. This development build still reports application version 0.8.0 but uses plugin ABI 6 because the shared Drawing command layout changed. Rebuild plugins made for the released ABI 4 SDK or development ABI 5. The sample build reads its actual target from the checker.

~~~json
{
  "schemaVersion": 1,
  "id": "flowgraph.signal",
  "version": "1.0.0",
  "name": "Signal",
  "icon": "icon.svg",
  "publisher": "FlowGraph",
  "category": "Examples",
  "description": "Clamp a signal level in scripts and show it in a form.",
  "compatibility": {
    "flowgraph": "0.8.0",
    "pluginAbi": 6,
    "platform": "windows",
    "architecture": "x64"
  },
  "modules": {
    "runtime": "runtime/Signal.dll",
    "gui": "controls/SignalUI.dll"
  },
  "controls": ["controls/Meter.flowui"]
}
~~~

## Contract

The manifest is a UTF-8 JSON object up to 256 KiB. Schema 1 rejects duplicate and unknown fields. The required fields are `schemaVersion`, `id`, `version`, `name`, `publisher`, `compatibility` and `modules`. Text values must be nonblank and single-line.

| Field | Meaning |
| --- | --- |
| `schemaVersion` | Integer 1 |
| `id` | Up to 128 ASCII characters, at least two dot-separated segments. Each starts with a lowercase letter and continues with lowercase letters, digits or hyphens. |
| `version` | Stable release number `major.minor.patch` with unsigned 32-bit decimal components and no extra leading zeros. |
| `name`, `publisher` | Display labels. Verify package provenance separately before installation. |
| `description`, `category`, `icon` | Optional summary, category and package-relative icon path. For example, `"icon": "icon.svg"` refers to a file beside `extension.json`. Use a square, self-contained SVG up to 256 KiB. If declared, the file must be present in the package. FlowStudio uses the standard Extensions icon when the field is omitted or the image cannot be displayed. |
| `compatibility` | All four fields in the example are required. The host version must satisfy the range. The positive integer ABI, platform (`windows`, `linux`, `macos`) and architecture (`x64`, `arm64`) must match. |
| `modules.runtime` | Required plugin under `runtime/`. Used by scripts and forms. |
| `modules.gui` | Optional GUI companion under `controls/`. Only GUI hosts should load it, after the runtime and form nodes. |
| `controls` | Optional array of unique `controls/*.flowui` paths. A package can supply form controls without a native GUI companion. |
| `capabilities` | Optional array of unique descriptive strings for discovery. |
| `dependencies` | Optional array of direct requirements such as `[{"id":"flowgraph.database","version":"^1.2.0"}]`. Each ID occurs once. Self-dependencies are invalid. |

Use `.dll` on Windows, `.so` on Linux and `.dylib` on macOS. Only explicit entry points are modules. Private libraries can accompany the runtime. Other conventional directories are `translations/`, `examples/` and `licenses/`.

Paths in the manifest are relative to the package root. Use forward slashes and components made of ASCII letters, digits, underscores, hyphens and periods. Empty components, leading or trailing periods, reserved Windows device names and symbolic links are rejected.

### Versions

The same syntax applies to the FlowGraph requirement and each dependency. Schema 1 supports these three forms for stable releases.

| Expression | Accepted versions |
| --- | --- |
| `1.2.3` | Exactly 1.2.3 |
| `>=0.8.0 <0.9.0` | Inclusive lower bound, one space and exclusive upper bound |
| `^1.2.3` | At least 1.2.3 and below 2.0.0. For `^0.2.3` the upper bound is 0.3.0. For `^0.0.3` it is 0.0.4. |

Start with the exact SDK version. Widen a range only after testing the SDKs it admits. A matching manifest is a preflight check. The loader still checks the binary interface.

## Try the first milestone

In a configured native build with tests, plugins and FlowGUI enabled, build the example package. Replace the build directory as appropriate.

~~~sh
cmake --build build/windows-release --target SignalPackage
build/windows-release/bin/fgext-check --host
build/windows-release/bin/fgext-check build/windows-release/FlowGUI/examples/SignalPlugin/package/Release/Signal
~~~

`SignalPackage` validates the staging directory and writes the archive beside it. The checker accepts an unpacked directory. It checks metadata, declared files and host compatibility without loading any native module. Check the result programmatically with `Manifest::inspect` and `Manifest::incompatibility` from `FlowGraph::Extensions`.

To try the shared module you just built, run the existing script against its staging directory. The sample prints `100` for input `120`.

~~~sh
build/windows-release/bin/flow --no-plugins --plugins build/windows-release/FlowGUI/examples/SignalPlugin/package/Release/Signal/runtime FlowGUI/examples/SignalPlugin/Level.flow
~~~

The command above exercises the legacy plugin path. See [project dependencies](ExtensionProjects.md) for the equivalent package-based workflow and the [roadmap](Extensions.md) for installation and verification plans.
