# FlowGraph

**FlowGraph is an embeddable C++20 visual scripting system.** Run node graphs inside your application with the runtime library, or embed the graph editor too so users can build and debug scripts in your UI.

**FlowStudio** is the desktop editor for command-line scripts and graphical forms. Connect nodes, run the graph and follow the highlighted links as each step executes.

[Download for Windows or Linux](https://github.com/MehrabiManaf/FlowGraph/releases/latest) · [FlowGUI guide](FlowGUI/README.md) · [Scripting guide](Docs/Scripting.md) · [Node reference](Docs/NodeReference.md) · [Embed FlowGraph](#embed-flowgraph-in-your-application)

![FlowStudio running hello.flow, highlighting each link as the loop counts to five in the Output Log](Docs/Images/flowstudio.gif)

## Try it

Extract the [latest release](https://github.com/MehrabiManaf/FlowGraph/releases/latest) and start `bin/flowstudio`. The Project Browser lets you start a **Flow Script** or a **FlowGUI Form**, open an existing project, explore **Examples**, or choose a guided exercise in **Tutorial Samples**.

| What you want to do | Open in FlowStudio | Run from the extracted folder |
|---|---|---|
| Watch a live dashboard | `examples/Charts.flowui` | `bin/flowgui examples/Charts.flowui` |
| Follow a loop through its branches | `examples/fizzbuzz.flow` | `bin/flow examples/fizzbuzz.flow` |
| Explore arrays, maps and functions | `examples/inventory.flow` | `bin/flow examples/inventory.flow` |

Press **F5** to run a script or preview a form. In a source checkout, the scripts live in `Examples/Scripts/` and the forms in `FlowGUI/examples/`.

### Explore examples

In **Project Browser → Examples**, choose a level and click a project. FlowStudio opens a fresh, editable copy. Use **Recent Projects** to return to a copy you have changed.

| Level | Projects | What to try |
|---|---|---|
| Beginner | Hello, FizzBuzz, Trail Journal | Follow a loop in Output Log or move a slider to update a progress bar. |
| Intermediate | Fibonacci, Inventory, Live Charts, Ticket Desks | Trace recursion, update a map, drive charts with a timer or share state between windows. |
| Advanced | [Disk Analyser](FlowGUI/examples/DiskAnalyser.flowui) | Press **F5**, choose a folder with **Browse**, then click **Analyse**. Select a slice to explore a subfolder. |
| Advanced | [Text File Compare](FlowGUI/examples/TextFileCompare.flowui) | Choose two UTF-8 files, optionally filter the lines by substring and click **Compare**. Scroll either pane to follow the matching lines. |

Disk Analyser uses the bundled FileSystem plugin to read file sizes. It groups smaller slices under **Others** and leaves the scanned files unchanged.

Text File Compare reads one line at a time with the bundled FileSystem plugin. Only matching lines enter the two string arrays. **Diff Lines** aligns them and **Append Text Block** highlights changed words in each pane. The editors share a vertical scroll group.

The x64 packages target Windows 10 or later and Linux with glibc 2.28 or newer. FlowStudio and FlowGUI use Direct3D 12 on Windows or Vulkan on Linux with X11 or Wayland. GLWidgets also provides an OpenGL fallback. The command-line runner `flow` works without a graphics device.

## What's new in 0.9.0

- **Compare text files** with the Advanced example. Filter before comparing, align insertions and deletions, and highlight changes inside a line. Text inputs can reject binary data.
- **Style a form once** with named text styles and embedded fonts. Format selected ranges, set alignment and spacing, or mix colors and fonts on one line. Try [text and dynamic controls](Docs/TextAndFormRoadmap.md).
- **Build interactive rows** with project forms in lists, trees and tables. Run `examples/DownloadQueue.flowui` and finish a transfer. The item keeps its progress even if its widgets are recycled.
- **Find nodes faster** with category and initials search. Expand **Advanced** to see additional pins. Existing connections remain visible. Reroutes no longer add VM steps to a profile.
- **Transform drawings** on a Canvas or an Image. Use **Set Transform** to scale, rotate and translate a group of shapes. **Reset Transform** restores the original coordinates for subsequent commands.
- **Rename graph members** with F2. Double-clicking a function opens its graph the first time and starts renaming once the graph is open.
- **Manage extensions** in FlowStudio. FileSystem and Graphics ship with the applications. See [Extension Manager](Docs/ExtensionManager.md) for installing optional packages and [Extension SDK](Docs/ExtensionSDK.md) for building them. Rebuild native extensions with the 0.9.0 SDK for ABI 7.

## Explore FlowGUI

### Design several windows and debug one application

A single `.flowui` file can hold multiple forms, shared actions and one graph program. In **Form Designer**, open **Project** to add a form, choose the startup window or embed a form inside another. In **Logic**, set a breakpoint in a shared function and follow calls from any window.

Try `examples/TicketDesks.flowui`. Issue a ticket, open another desk and issue the next ticket there. Each desk remembers its own last ticket. Both increment the same counter.

![Signal Desk in Form Designer with the control palette, widget inspector, gauge and form settings](Docs/Images/designer.png)

Open `examples/SignalDesk.flowui` and press **F5**. Move the slider to change the gauge and add a sample. Try **View → History** and the **History** toolbar button. They share one action. Preview runs with the debugger attached. The standalone runner opens the same project with `bin/flowgui examples/SignalDesk.flowui`.

### Draw with or without a window

From the extracted package folder, run `bin/flow examples/DrawBadge.flow`. The script uses the bundled **Graphics** plugin to draw the ring below and save it as `Badge.png`. Choose a folder where you can write files.

![The turquoise ring on a dark background produced by DrawBadge.flow](Docs/Images/badge.png)

Try the same drawing commands on a FlowGUI canvas. Open `examples/SignalBoard.flowui` and click the canvas to move the beacon and see its snapshot in Image View.

### Upgrade a project

Open a copy of your project and check **Compile Results** for migration warnings. These older nodes still run in 0.9.0. Use the following replacements when editing your graph.

| Deprecated node | How to migrate |
| --- | --- |
| File Name, Parent Folder, Extension | Use the matching **Name**, **Folder** or **Extension** output of **Split Path**. Expand **Advanced** for **Stem**. |
| Write Line | Enable **New Line** under **Advanced** on **Write Text**. The default keeps existing Write Text output unchanged. |
| Draw Polyline, Draw Polygon | Use **Draw Path**. Enable **Closed** for polygons and set the Pen and Brush to match the old shape. |

For a rotated shape with an upright caption, set **Translation** to (120, 80), **Rotation** to 30 degrees and **Scale** to (2, 1). Draw the shape around (0, 0), then **Reset Transform** and draw the caption at (120, 80). **Pivot** changes the local center of scaling and rotation. **Combine** applies the new transform inside the current coordinate system.

Rebuild native plugins with the matching 0.9.0 Extension SDK. The plugin ABI has changed from 4 in 0.8.0 to 7 in 0.9.0.

### Watch a live dashboard

Open `examples/Charts.flowui` and press **F5**. A timer updates the dashboard every 250 ms. Toggle **Live updates**, move a chart to a different dock, or change the timer interval in the root layout's **Details** panel.

![The Charts example running in flowgui with a line chart, pie chart, treemap and stacked bars](Docs/Images/charts.png)

## Learn in FlowStudio

**Help → Tutorials** starts a tour of the panels in the current workspace. Finish the tour or start a short exercise. **Help → Tutorial Samples** opens five projects that wait for you to complete each step.

| Project | What you practice |
|---|---|
| Dice Roller | Create a function and roll a die with a chosen number of sides. |
| Gem Vault | Store gems in a map and inspect a key in Watch. |
| Click Counter | Connect a button to a counter and update a label. |
| Ticket Booth | Compare row and column layouts, then calculate ticket totals from a toolbar and a context menu using one shared action. |
| Wave Monitor | Use a timer to feed a live line chart. |

## Debug a graph

Click a node and press **F9** to set a breakpoint. Press **F5** to run, inspect the call stack, variables and watches, and step into a function. Hover over a pin to see its value. In a form, Preview connects to the same debugger.

![FlowStudio paused at a breakpoint with the current node, call stack and variables visible](Docs/Images/debugger.png)

### Open FlowGraph files from your desktop

Keep the extracted package in the folder where you want to use it. To register its file types for your account, run
`.\bin\flowstudio.exe --register-file-types` on Windows or `bin/flowstudio-desktop install` on Linux. The Linux helper uses
`shared-mime-info` to register the types and adds FlowGraph Studio to the applications menu.

Choose **FlowGraph Studio** under **Open with** in your file manager. Set it as the default there to open `.flow` scripts
and `.flowui` forms in the editor with a double-click.

To remove the integration, run `.\bin\flowstudio.exe --unregister-file-types` or `bin/flowstudio-desktop uninstall`
before removing the extracted folder. When upgrading to a different folder, register the new copy to update the launcher.

## Embed FlowGraph in your application

### Run scripts with the C++ runtime

Link `FlowGraph::Core` to give your application a scripting API. The runtime has no UI dependency. Register the events your application raises and the C++ functions, classes and properties a script can use. The host controls when scripts run and which plugins to load.

For example, a simulation can raise a `Tick` event and let the graph call a logging function. The host loads and compiles the graph once and keeps the instance for later ticks.

```cpp
#include <FlowGraph/Runtime.hpp>
#include <cstdio>

fg::Runtime rt;
rt.registry().addEvent("Tick", {{"DeltaTime", "float"}});
rt.registry().addFunction("Game.Log", [](const std::string& s) { std::puts(s.c_str()); }, {"Text"});

auto loaded = rt.loadScript("level.flow");
if (!loaded.ok()) return;
auto program = rt.compile(loaded.script);
if (!program->ok()) return;
fg::Instance instance(program);
instance.callEvent("Tick", {0.016});
```

The [embedding guide](Docs/Embedding.md) covers host events, plugins, execution limits, hot reload and debugging a running script. The C++ runtime supports structs, arrays, maps, bytes and parameters passed by value or reference. Use `AsyncExecutor` to run scripts on a worker thread.

### Let users edit and debug scripts inside the host

Give users a graph editor that knows the same events and types as your runtime. The host chooses which document to edit, applies changes on Save and supplies the running executor for the debugger. Users can set breakpoints, inspect values and continue while the host owns execution.

| Host UI | Editor integration |
|---|---|
| GLWidgets | Link `FlowGraphGLEditor` in a source build. Configure `fged::gl::EmbeddedHost` to put the editor on a page in your own window. |
| Qt 6 | Link `FlowGraph::ScriptEditor` and implement `fged::EditorHost` for the Qt editor. |

The downloads include the runtime SDK. Build the editor libraries from source. The runtime is MIT licensed and the editors are GPL-3.0-only. See [License](#license).

In the [embedded example](https://github.com/MehrabiManaf/FlowGraph/tree/master/Examples/Embedded), the host raises a **NewMessage** event and the graph fills a table. Build `embedded_example_gl` and launch it with `--load Examples/Embedded/Scripts/list.flow` to edit that graph in the host. A Qt version uses the `fged::ScriptEditor` library.

![The GLWidgets host's Script Editor tab with NewMessage wired to Add Row](Docs/Images/embedded.png)

## The pieces

* **Runtime** (`Core/`): types and reflection, compiler, interpreter, debugger, built-in nodes, plugins. An application
  that only needs to *run* scripts links only this.
* **Executor / AsyncExecutor** (`Core/`): run scripts without blocking the host.
* **ScriptEditor** (`Editor/`): the Qt editor as a library, for Qt applications that let their users create, change, run and
  debug scripts.
* **flow** (`Apps/Flow/`) runs command-line scripts with `Main(Args: array<string>)` as the entry point.
* **FlowStudio** (`Apps/Studio/`) edits and debugs command-line scripts and graphical forms. It uses
  [GLWidgets](https://github.com/MehrabiManaf/GLWidgets) and the graph editor in `GLEditor/`.
* **FlowGUI** (`FlowGUI/`) provides the form runtime and the designer workspace. The standalone `flowgui` runner opens saved forms.
* **FileSystem** (`Plugins/FileSystem/`) provides file and folder nodes for scripts and graphical forms.
* **[Graphics](Plugins/Graphics/README.md)** reads, draws and saves images in both runners. Try [Draw Badge](FlowGUI/examples/DrawBadge.flow) without a window or [Signal Board](FlowGUI/examples/SignalBoard.flowui) in FlowStudio.

Also: `Examples/` (sample scripts, `flowstudio-qt` - FlowGraph Studio on the Qt editor library - and the embedded example),
`Tests/`, `Docs/`.

## Build

Windows with MSVC 2022, or Linux with GCC 13, and CMake 3.24 or newer. flowstudio needs nothing else on Windows; on Linux, the
headers SDL3 builds with (X11, Wayland, the input methods: see `.github/workflows/ci.yml`). Qt 6.9 is only for the Qt editor
library and its examples, built when CMake finds Qt (`QT_DIR` names the Qt kit):

```
git submodule update --init --recursive
cmake --preset windows-release      # or linux-release; core-only: the runtime and flow only
cmake --build --preset windows-release
ctest --preset windows-release
```
The programs are in `build/<preset>/bin`. `FG_BUILD_GLEDITOR` (flowstudio), `FG_BUILD_FLOWGUI` (graphical projects and their runner), `FG_BUILD_EDITOR` (the Qt editor: `AUTO`, `ON`,
`OFF`), `FG_BUILD_TESTS`, `FG_BUILD_EXAMPLES` and `FG_BUILD_PLUGINS` switch parts on or off. To use FlowGraph from another CMake project, install it and `find_package(FlowGraph)`: see
[Docs/Embedding.md](Docs/Embedding.md#building-against-flowgraph).

## flow, flowgui and FlowStudio

`flow script.flow [arguments...]` runs a script: its `Main` event gets the arguments, the **Exit** node gives the exit code. It
loads the plugins in the `plugins` folder next to it and in `FLOW_PLUGIN_PATH`; `flow --help` lists its options.

Pass a `.flow` or `.flowui` file to `flowstudio` to open it directly. Choose **File → Project Browser** to switch projects. For scripts, **Debug → Launch Configurations** manages the `.flowlaunch` file beside the script.

Use `flowgui --check form.flowui` to check a form and its logic without opening a window. The [bundled extensions](Docs/ExtensionManager.md#bundled-extensions) include **FileSystem** for file operations and **Graphics** for still images and drawing. Both runners and FlowStudio load plugins from the `plugins` directory beside the executable and from `FLOW_PLUGIN_PATH`.

The planned **Media** plugin for audio and video will be a separate download. The standard packages do not require FFmpeg.

In development builds, open **File → Extensions** in a script or form to install a trusted `.fgext` file. Select its version in the list, choose **Add to project** and save. The [Extension Manager guide](Docs/ExtensionManager.md) covers offline installation, version management and signed downloads in configured builds.

### Profile a script

Open **View > Panels > Script Profiler** before or during a Studio run.
Sibling blocks follow the order of their first appearance in the capture.
Repeated visits add time to the same block. Each script function call has a block with its entry, body nodes
and return directly below it in execution order. **Execution** shows elapsed time inside nodes,
including synchronous native work. By default, each execution node includes the cost of evaluating its pure inputs.
Toggle **Pure node details** to start a fresh interval and change whether those inputs appear individually.
**Waits** shows time suspended by nodes such as Delay. Wider bars took more time.
Click a bar to zoom, or select a **Hotspots** entry to jump to its node. The list shows up to ten nodes
with the highest own time in the selected view, alongside their total time including children.
**New interval** starts a fresh capture, and closing the panel stops recording. To try a recursive script, run
`flowstudio Examples/Scripts/fibonacci.flow --profile --run` from the repository root.

![Script Profiler showing recursive Fibonacci calls in execution order](Docs/Images/profiler.png)

**[Docs/Scripting.md](Docs/Scripting.md)** has the keys of the editor, the launch configurations, `flow`'s options, how the
nodes behave and the FileSystem plugin; **[Docs/NodeReference.md](Docs/NodeReference.md)** lists every built-in node.

## Development roadmap

Use the [Extension SDK guide](Docs/ExtensionSDK.md) to build a standalone node or a package with GUI controls. The [extension roadmap](Docs/Extensions.md) describes packaging, installation and project dependencies. FileSystem and Graphics stay bundled. Larger extensions will be available separately.

The next planned plugins are **Media** for audio and video processing and **Network** for exchanging data between running applications. Native executable export and cross-compilation remain longer-term goals. FlowGraph 0.9 runs scripts and forms in the FlowGraph VM.

The [text and forms guide](Docs/TextAndFormRoadmap.md) explains Unicode string operations, building rows in Logic, editing text and the remaining work on reusable views and typography.

## Languages

*View > Language* chooses the language of the editor and of the nodes (in flowstudio it applies at once; in the Qt editor, at
the next start). Only texts change - the layout stays left to right - and scripts do not depend on the language: a script made in one language opens unchanged in any
other. Persian is reviewed; the other languages are machine translations waiting for a native speaker, and corrections are
welcome (see [CONTRIBUTING.md](https://github.com/MehrabiManaf/FlowGraph/blob/master/CONTRIBUTING.md#translations)).

## License

FlowGraph has two licenses; `LICENSE` lists which part has which, and every source file names its own in an SPDX line.

| Part | License |
|-|-|
| `Core/` (FlowGraphCore), `Extensions/` (extension packages), `EditorCore/` (what the editors share), `Apps/Flow/` (`flow`), `Plugins/FileSystem/`, `Plugins/Graphics/`, the tests, tools and build files | **MIT** (`LICENSES/MIT.txt`) |
| `GLEditor/` and `Apps/Studio/` (`flowstudio`), `FlowGUI/` and `Apps/FlowGUI/` (`flowgui`), `Editor/` (the Qt ScriptEditor library), `Examples/QtStudio/` (`flowstudio-qt`), `Examples/Embedded/` | **GPL-3.0-only** (`LICENSES/GPL-3.0.txt`) |

The runtime can be used in any application, closed source included, and plugins may have any license. The Qt editor is GPL
because it is built on KDDockWidgets (GPL-2.0-only or GPL-3.0-only, `ThirdParty/KDDockWidgets`): an application that embeds
the editor is a work based on GPL code. Qt, which only the Qt editor uses, is used under the LGPL-3.0 (`LICENSES/LGPL-3.0.txt`).
FlowStudio and FlowGUI are built on GLWidgets (MIT, `ThirdParty/GLWidgets`) and the libraries it links in, all under permissive licenses
(SDL3, FreeType, HarfBuzz, SheenBidi, libunibreak, ThorVG, the Vazirmatn font).

## About

FlowGraph is developed by Abdolmanaf Mehrabi Sisakht, with the assistance of AI tools, which supported the coding process,
debugging and problem-solving.
