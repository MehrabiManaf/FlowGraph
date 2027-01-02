# FlowGraph Extension SDK

Build a native `.fgext` without a FlowGraph source checkout. The separate SDK contains FlowGraphCore, its public headers, CMake helpers, `fgext-check` and two examples. Get `flow`, `flowgui` and FlowStudio from the matching application build. Extract the SDK into its own directory.

Use CMake 3.21 or newer and a native C++20 toolchain compatible with the application. Match the CPU, C++ runtime, compiler ABI and build configuration. On Windows use the x64 Visual Studio developer shell. On Linux use a compatible compiler and standard library on the oldest distribution you support.

Run `bin/fgext-check --host` in the SDK directory to see the version, plugin ABI, platform and architecture. FlowGraph 0.9.0 reports ABI 7. Rebuild plugins compiled against development ABIs 5 and 6. The original 0.8.0 release uses ABI 4 and cannot load these samples.

## Start with a single node

From the extracted SDK root, build Temperature in PowerShell or Bash. Its entire implementation is in `examples/Temperature/Temperature.cpp`. In Windows Command Prompt replace `$PWD` with `%CD%`.

```sh
cmake -S examples/Temperature -B build-temperature "-DCMAKE_PREFIX_PATH=$PWD" -DCMAKE_BUILD_TYPE=Release
cmake --build build-temperature --config Release --target TemperaturePackage
```

Open a project in FlowStudio. Choose **File → Extensions → Install from file…** and select the `.fgext` under `build-temperature/package/Release`. Open `examples/Temperature/examples/Convert.flow` and run it. The script converts 20 °C to 68 °F and prints `68.0`. To use the node in a different project, select Temperature in **Installed**, click **Add to project** and save.

## Build Signal

Signal shares a runtime node between scripts and forms. Its optional companion registers a GUI-only node, and the package also contains a reusable meter control.

```sh
cmake -S examples/Signal -B build-signal "-DCMAKE_PREFIX_PATH=$PWD" -DCMAKE_BUILD_TYPE=Release
cmake --build build-signal --config Release --target SignalPackage
```

Install the archive from `build-signal/package/Release`. Run the generated `build-signal/package/Release/Level.flow` to see `100` and open `examples/Signal/Panel.flowui` to try the meter.

For local testing without installation, set `FLOW_EXTENSION_PATH` for your runner process to the **absolute** directory containing the generated `extension.json`, for example `build-signal/package/Release/Signal` under the SDK root. Run `flow` on the generated script and `flowgui --check` on the form. Use a fresh process after rebuilding a loaded module.

## Package your own extension

Copy the Temperature source directory into a new repository and point CMake at the SDK with `-DCMAKE_PREFIX_PATH:PATH=/path/to/sdk`. Change the package ID, publisher, version and node names. Update any example project's recorded dependency and node references.

```cmake
cmake_minimum_required(VERSION 3.21)
project(MyExtension LANGUAGES CXX)
find_package(FlowGraph REQUIRED COMPONENTS ExtensionSDK)
flowgraph_add_plugin(MyExtension MyExtension.cpp)
flowgraph_package_extension(MyExtensionPackage
    RUNTIME MyExtension MANIFEST extension.json.in
    FILES icon.svg licenses/LICENSE.txt)
```

Use `FG_PLUGIN(reg)` from `<FlowGraph/Plugin.hpp>` to register nodes. In the manifest template, `@host@` expands to a JSON compatibility object. Use `"@runtime@"` for the runtime library and `"@gui@"` only when a companion is present. See `Docs/ExtensionManifest.md` for the package schema.

| Package option | What it includes |
| --- | --- |
| `RUNTIME` | Required native module target, placed in `runtime/` |
| `GUI` | Optional companion target, placed in `controls/` |
| `FILES` | Files with portable, source-relative paths preserved in the archive |
| `CONTROLS` | Form files copied by filename into `controls/`. Declare each in the manifest. |
| `RUNTIME_FILES`, `GUI_FILES` | Private libraries or assets placed beside the corresponding module |
| `TEST` | Optional CTest name for running the packaging step |

Build the package target on each native platform. It checks the staged files and compatibility metadata before creating the ZIP-format `.fgext`. The checker does not execute module code. Test the resulting archive with the matching runners before publishing. Distribute only the extension archive and its required licenses. FlowGraphCore comes from the host.

## Ship private libraries

Build the Temperature sample with `-DTEMPERATURE_SHARED_HELPER=ON` to package a second library next to its runtime module. Link the module to the helper and include the helper through `RUNTIME_FILES`. Use `GUI_FILES` for the dependencies of a GUI companion. Keep platform-specific dependencies beside the module that imports them. On Linux, give transitive dependencies their own relative runpath as needed. On Windows, use distinct DLL names to avoid collisions between unrelated packages in one process.

Test an extracted archive on a clean host with the same ABI. A successful manifest check alone cannot detect missing imports. A package can be up to 512 MiB compressed and 1 GiB unpacked, with at most 512 MiB per file.

## Automate builds

Copy `templates/ExtensionCI.yml` to `.github/workflows/extension.yml` in the standalone Signal repository. For another extension change the target and artifact names. Once a FlowGraph release includes the SDK, run the workflow with its numeric version. It checks the SDK download against the release checksums, then builds and uploads Windows and Linux artifacts for review.

## Build the SDK from source

From a FlowGraph checkout with Ninja available, run the following commands.

```sh
cmake --preset core-only
cmake --build --preset core-only --target FlowGraphSDK
```

The SDK appears under `build/core-only/sdk/Release`. A configured native shared build with installation enabled also supports the `FlowGraphSDK` target. Use separate installation prefixes for the application and the SDK because each provides its own FlowGraph CMake package.
