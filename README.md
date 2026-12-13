# FlowGraph

**Visual scripting for C++ applications**, in the style of Unreal's Blueprints. Users build scripts as node graphs in an
editor and debug them step by step; your application runs them in a small interpreter, and they call your own C++ classes.

![FizzBuzz running in flowstudio: each link lights up when the execution takes it](Docs/Images/flowstudio.gif)

* **Made to be embedded.** The runtime is a C++20 library with no Qt in it: load, check and run scripts, make your classes,
  functions and events available to them. Scripts can also run on a worker thread, so your application never waits for them.
* **A real debugger.** Breakpoints, step over / into / out, the call stack, the script's variables and watches, values shown
  when you hover a pin - also on a script your application is running right now.
* **Ready to use on its own.** `flow script.flow` runs a script from the command line, like `python script.py`; `flowstudio`
  (FlowGraph Studio) edits, runs and debugs it.
* **Scripts have their own data.** Functions with parameters by value, by reference or const; local variables; arrays and
  maps; **structs** the script declares (a `Contact` with a `Name`, an `Age` and a `Home` that is a `Point`); **bytes** for
  binary data; and the classes and enums of your application.
* **Safe with scripts users write.** Every script is checked against what the application provides before it runs. Limits keep a
  script you do not trust from running away, and a changed script can be reloaded while the application runs.
* **Extensible.** Plugins add classes, functions, enums and nodes; a plugin built for another version is refused, not run.
  The **FileSystem** plugin comes with it: open, read and write files (text or binary); copy, move, list and delete files
  and folders.
* **In 10 languages.** The editor speaks English, Persian, Chinese, Spanish, German, Japanese, Portuguese, French, Russian and
  Korean (most of them machine translations: reviews are welcome). It comes in five color schemes and seven styles.

![The debugger paused in a loop: the call stack and the script's variables](Docs/Images/debugger.png)

## Try it

Download the package for Windows or Linux from [Releases](https://github.com/MehrabiManaf/FlowGraph/releases) and unzip it. Start
`bin/flowstudio`, open `examples/fizzbuzz.flow` (*File > Open*) and press **F5**: *Debug > Execution Speed* slows the run down
so you can follow it. In a terminal, `bin/flow examples/fizzbuzz.flow` runs the same script without the editor. The other
examples show functions and containers (`inventory.flow`), structs (`contacts.flow`), files (`files.flow`) and bytes
(`bytes.flow`).

On Linux the package runs on distributions with glibc 2.28 or newer: RHEL / CentOS / Alma / Rocky 8 and 9, Debian 10, Ubuntu
20.04 and newer. `flowstudio` uses the system's X11 or Wayland and draws with Vulkan (the graphics driver's, or Mesa's); on
Windows it draws with Direct3D 12. `flow` needs none of them.

### Open FlowGraph files from your desktop

Keep the extracted package in the folder where you want to use it. To register its file types for your account, run
`.\bin\flowstudio.exe --register-file-types` on Windows or `bin/flowstudio-desktop install` on Linux. The Linux helper uses
`shared-mime-info` to register the types and adds FlowGraph Studio to the applications menu.

Choose **FlowGraph Studio** under **Open with** in your file manager. Set it as the default there to open `.flow` scripts
and `.flowui` forms in the editor with a double-click.

To remove the integration, run `.\bin\flowstudio.exe --unregister-file-types` or `bin/flowstudio-desktop uninstall`
before removing the extracted folder. When upgrading to a different folder, register the new copy to update the launcher.

## Put it in your application

```cpp
#include <FlowGraph/Runtime.hpp>

fg::Runtime rt;
rt.registry().addEvent("Tick", {{"DeltaTime", "float"}});                          // what your application raises
rt.registry().addFunction("Game.Log", [](const std::string& s) { puts(s.c_str()); }, {"Text"});   // what scripts may call

auto loaded = rt.loadScript("level.flow");                                         // read, and check it fits this application
auto program = rt.compile(loaded.script);
fg::Instance instance(program);
instance.callEvent("Tick", {0.016});
```

Your users get an editor that does what `flowstudio` does: `fged::ScriptEditor`, the Qt editor library, is a class your Qt
application creates, with an `EditorHost` that tells it what *Run* means in your application. The [embedded example](Examples/Embedded) is a complete one:
an application whose tables are filled by scripts, edited and debugged while it runs. **[Docs/Embedding.md](Docs/Embedding.md)**
has the rest: your classes as nodes, plugins, limits for scripts you do not trust, hot reload, running without blocking, the
editor's modes.

The same message-table host is also available on GLWidgets. Build `embedded_example_gl` and run it
with `--load Examples/Embedded/Scripts/list.flow` to see incoming messages populate a table and edit its graph in-process.

![An application and its script editor: the table on the left is filled by the script on the right](Docs/Images/embedded.png)

**Licenses:** the runtime and `flow` are **MIT**, so they can go into any application, closed source included. The editors and
`flowstudio` are **GPL-3.0** (the Qt editor is built on KDDockWidgets), so an application that embeds the editor is GPL too. See
[License](#license).

## The pieces

```
 your application                                           standard applications
 ┌──────────────────────────────┐                           ┌───────────────────────────────┐
 │ runtime only                 │  FlowGraphCore            │ flow         runs a script    │
 │   load / check / run scripts │  (no Qt)                  │ flowstudio   edit, run, debug │
 ├──────────────────────────────┤                           │              (GLWidgets)      │
 │ + Executor / AsyncExecutor   │  non-blocking execution   └───────────────────────────────┘
 ├──────────────────────────────┤                               both raise only one event:
 │ + ScriptEditor (library)     │  FlowGraph::ScriptEditor      Main(Args: array<string>)
 └──────────────────────────────┘  (Qt 6 + KDDockWidgets)
```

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

Also: `Examples/` (sample scripts, `flowstudio-qt` - FlowGraph Studio on the Qt editor library - and the embedded example),
`Tests/`, `Docs/`.

## Build

Windows with MSVC 2022, or Linux with GCC 13, and CMake 3.24 or newer. flowstudio needs nothing else on Windows; on Linux, the
headers SDL3 builds with (X11, Wayland, the input methods: see `.github/workflows/ci.yml`). Qt 6.9 is only for the Qt editor
library and its examples, built when CMake finds Qt (`QT_DIR` names the Qt kit):

```
git submodule update --init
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

Start `flowstudio` to create or open a project from the **Project Browser**. Pass `script.flow` or `form.flowui` on the command line to open it directly.
To switch projects in the same session, choose **File → Project Browser…** from the script editor, Form Designer, or Logic.
The first Flow Script and FlowGUI Form opened interactively each offer a workspace tutorial. Progress is saved between launches. Use **Skip** to dismiss a tutorial or **Help → Tutorials** to start it again.
For scripts, **Run** uses the launch configuration stored beside the script (`script.flowlaunch`, **Debug → Launch Configurations**).
For graphical forms, **Form Designer** edits the UI, **Logic** edits its event graphs, and **Run** opens a debug Preview.
Use `flowgui form.flowui` to run a saved form. See the [FlowGUI guide](FlowGUI/README.md).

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

**[Docs/Scripting.md](Docs/Scripting.md)** has the keys of the editor, the launch configurations, `flow`'s options, how the
nodes behave and the FileSystem plugin; **[Docs/NodeReference.md](Docs/NodeReference.md)** lists every built-in node.

## Languages

*View > Language* chooses the language of the editor and of the nodes (in flowstudio it applies at once; in the Qt editor, at
the next start). Only texts change - the layout stays left to right - and scripts do not depend on the language: a script made in one language opens unchanged in any
other. Persian is reviewed; the other languages are machine translations waiting for a native speaker, and corrections are
welcome (see [CONTRIBUTING.md](CONTRIBUTING.md#translations)).

## License

FlowGraph has two licenses; `LICENSE` lists which part has which, and every source file names its own in an SPDX line.

| Part | License |
|-|-|
| `Core/` (FlowGraphCore), `EditorCore/` (what the editors share), `Apps/Flow/` (`flow`), `Plugins/FileSystem/`, the tests, tools and build files | **MIT** (`LICENSES/MIT.txt`) |
| `GLEditor/` and `Apps/Studio/` (`flowstudio`), `FlowGUI/` and `Apps/FlowGUI/` (`flowgui`), `Editor/` (the Qt ScriptEditor library), `Examples/QtStudio/` (`flowstudio-qt`), `Examples/Embedded/` | **GPL-3.0-only** (`LICENSES/GPL-3.0.txt`) |

The runtime can be used in any application, closed source included, and plugins may have any license. The Qt editor is GPL
because it is built on KDDockWidgets (GPL-2.0-only or GPL-3.0-only, `ThirdParty/KDDockWidgets`): an application that embeds
the editor is a work based on GPL code. Qt, which only the Qt editor uses, is used under the LGPL-3.0 (`LICENSES/LGPL-3.0.txt`).
flowstudio is built on GLWidgets (MIT, `ThirdParty/GLWidgets`) and the libraries it links in, all under permissive licenses
(SDL3, FreeType, HarfBuzz, SheenBidi, libunibreak, ThorVG, the Vazirmatn font).

## About

FlowGraph is developed by Abdolmanaf Mehrabi Sisakht, with the assistance of AI tools, which supported the coding process,
debugging and problem-solving.
