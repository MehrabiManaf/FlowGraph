# FlowGUI

FlowGUI designs GLWidgets interfaces and runs their event handlers as FlowGraph scripts.

- Open a **FlowGUI Form** in FlowStudio's Project Browser. **Form Designer** edits the form, and **Logic** hosts the FlowGraph graph editor. Drag either tab out of the title bar to float it. Drag the tab back or close its separate window to rejoin the two tabs.
- **flowgui** runs a saved `.flowui` form. It shares its form loader, control catalog and execution engine with Designer Preview.

## Build

Build from the FlowGraph repository root with CMake 3.24 or later, Ninja, and a C++20 toolchain. On Windows, configure from a Visual Studio x64 developer prompt. Initialize the GLWidgets submodule before building. `FlowGUI::Runtime` supplies the form model and execution library. `FlowGUI::Designer` supplies the workspace that FlowStudio hosts. To build the form runner independently of the editors, configure with `-DFG_BUILD_FLOWGUI=ON -DFG_BUILD_GLEDITOR=OFF -DFG_BUILD_EDITOR=OFF`.

```sh
git submodule update --init ThirdParty/GLWidgets
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DFG_BUILD_FLOWGUI=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

## Try the dashboard

```sh
build/bin/flowstudio FlowGUI/examples/Dashboard.flowui
build/bin/flowgui FlowGUI/examples/Dashboard.flowui
```

Choose **FlowGUI Form** in the Project Browser or **File → New Form** in the Designer to start with an empty Vertical Layout. Drag a control or layout from **Palette** onto the canvas or into **Inspector**. To move an existing item, drag it from either view. In Inspector, aim at the middle of a layout row to place the item inside, or at a row edge to place it before or after that row. Dropping into a grid uses the first available cell that fits the item. Drop on another item in the same grid to swap compatible cells. Select an item in **Inspector** or on the canvas to edit its **Property** and **Value** columns in **Details**.

## Build a nested layout

Open `examples/NestedDashboard.flowui` for a dashboard that uses Grid, Horizontal, and Vertical layouts. Drag a layout from the **Layouts** section onto the canvas, then drop controls or other layouts inside it. Layout names appear in **Inspector**. Drag an empty area of a nested layout to move it on the canvas. A line in horizontal and vertical layouts marks the insertion point.

In **Details**, edit the layout type, grid dimensions, and content margins, or set an item's alignment and size policy on each axis. Margins are measured in logical pixels and apply inside the layout, around its children. Start and End follow the form's writing direction. **Form → Preview** (F5) and `flowgui` use the same layout rules.

The **Palette** groups draggable items into **Controls**, **Charts**, and **Layouts**. Each group can collapse. **Details** groups related properties, including alignment and sizing under **Slot** and graph entry points under **Events**.

The **Grid Rows** and **Grid Columns** sections show each track's sizing and weight side by side. **Automatic** fits tracks whose items stay at their content size and grows tracks with expanding content. **Fit to Content** reserves the preferred content size when room permits. **Weighted** divides the space left after reserving content-sized tracks and gaps. Weights 1 and 3 produce one quarter and three quarters of that space when both tracks can meet their minimum sizes. A track that hits its minimum is held there and the other weighted tracks share the remaining space. Items in a stack use the same modes under **Slot → Stack sizing**. A fixed-size item in a stack retains its size.

Select a button and choose **Edit Logic** on the **Clicked** row under **Events** to open its event graph. **File → Save** saves the form and its graph together. Press **F5** in either workspace to open or raise the current document's single Preview window. Designer attaches its debugger to Preview automatically. Set a breakpoint with **F9**, trigger the event in Preview, and use **F5** to continue or the **Debug** menu to step. Closing Preview or changing the form or graph ends the debug session. The standalone `flowgui` runner executes the form independently. Press **Refresh** twice in the dashboard to alternate the example chart data.

The Designer toolbar has commands to create, open, save, and preview a form, select the root layout, and delete the selected item. Open **Details → Events** for the root layout to add the `Form.HeartBeat` event. **HeartBeat Frequency (Hz)** defaults to 1, accepts 0.1 through 60, and uses 0 to disable the event. Preview and the standalone runner skip ticks while an earlier heartbeat is queued or running.

Select an item and press Delete on the canvas or in **Inspector**, or choose **Form → Delete Item**. Designer asks for confirmation when deleting a layout with children or when the selection has bindings in Logic. Its nodes and connections stay in Logic, where references to the deleted item report errors. Control events are registered as transient, and host events registered through the standard FlowGraph API remain permanent.

`flowgui --check FORM.flowui` loads the form and checks its graph without opening a window.

## Configure controls and handle events

Open `examples/ControlDashboard.flowui` in Designer. It uses a fixed toolbar row, a button spanning both columns, two named line series, and a donut chart. **Form → Root Layout → Events → Opened** opens the startup event. Preview fills the charts through Logic. Clicking a pie slice or a line point shows its label or series key in the button. Clicking the button restores the chart view.

- **Button** has editable text, an optional Inspector name, tooltip, initial visibility and enabled state. Appearance can follow the theme, use the accent or warning style, or use a custom `#RRGGBB` color. Use `Clicked` for activation and the advanced `Pressed` and `Released` events for input transitions. Logic can set text, visibility, enabled state and accent color. An empty accent color restores themed styling.
- **Label** displays text with optional wrapping, alignment, font size, and color. Logic can read or change the text and set its color.
- **Line Edit** accepts single-line input. Set its initial text and placeholder in Details. `Text Changed` reports user edits and `Submitted` reports the text when the user presses Enter. Logic can read or set the text, set the placeholder, and enable or disable the field.
- **Check Box** has a caption and an initial checked state. Logic can use `Is Checked` and `Set Checked`. `Toggled` reports the new checked state after user interaction. Logic setters update the controls without raising these user-input events.
- **Combo Box** has keyed items, an initial selection, and optional search. Configure the items in Details or use `Set Items` with labels and optional keys. `Selection Changed` returns the selected key and text. Use `Get Selected Key` and `Set Selected Key` in Logic.
- **Spin Box** accepts numbers with an initial value, range, step size and decimal precision. Logic can use `Get Value` and `Set Value`. `Value Changed` fires on user input.
- **Table View** has keyed columns defined in Details. Use `Add Row` or `Set Rows` with text values in column order. Short rows display empty cells. `Get Cell` and `Set Cell` take a zero-based row number and a column key. Enable **Editable cells** in Details to receive `Cell Edited` events.
- **Tab View** is in **Palette → Layouts**. Use **+** in Details → Pages to add pages, then drop controls and layouts onto each page or its Inspector entry. Click a tab to switch pages while designing. Choose **Initial tab** for runtime and use `Get Active Tab` or `Set Active Tab` with the page's ID in Logic.
- **Text Edit** accepts multiple lines and supports read-only mode and line numbers. Use `Append Line` for a log, or `Get Text` and `Set Text` for editable content.
- **List View** displays keyed items. Define initial items in Details or populate the list with `Set Items` and `Add Item`. Selection and activation report the item's key and text.
- **Tree View** displays keyed nodes with optional parents. Set the initial tree in Details or use `Add Node` in Logic. Supply an existing parent key for a child or leave it empty for a root. `Remove Node` removes the branch. Logic can expand a node or select it by key.
- **Menu Bar** is available in **Palette → Controls**. Use the menu bar's **+** button on the canvas to add a menu. Open a menu to add actions, submenus and separators, or click an item to edit its text. **Details → Menus** also exposes action keys and their enabled and checked states. **Details → Appearance → Show in title bar** moves the selected menu bar to the title bar in Preview and in the standalone form. **Action Triggered** reports the unique action key and checked state. Logic can use **Set Action Enabled** and **Set Action Checked**.
- **Line Chart** supports numeric or time X values, fitted or manual Y ranges, a live view window, and a second axis. Configure keys, labels, colors, rendering mode, markers and initial Y values under **Series**. `Set Values` uses sequential X values on the first series. `Points From Columns` builds typed points for `Set Points` and `Append Points`. An empty series key selects the first series, and setting data on a new key creates that series. Charts report the key and data coordinates of a clicked point, and user pan or zoom can raise `View Changed`.
- **Pie Chart** supports named slices with optional colors and parent keys, percentages, a donut hole, and a limit on visible slices. `Slices From Columns` creates a flat set. `Make Slice` accepts a parent key for hierarchical data. `Set Slice Value` adds or updates a slice by name. Increase **Path Levels** in **Details** to add a string pin for each nested level. For example, `Set Slice Value(Cat1, Cat2, 20)` creates or updates Cat2 inside Cat1. Parent slices display the sum of their children. `Set Slices` replaces the data, and `Set Focus` changes the active branch. Slice and drill events report keys separately from labels.
- **TreeMap** shows hierarchical values as areas. Add initial tiles and choose their parent, value, and color under **Tiles**. **Visible levels** controls the number of levels shown. In Logic, use `Set Tile Value` and **Path Levels** for a path, or `Set Named Tiles` to update several keys at once. Build an array with `Make Tile` or `Tiles From Columns` and pass it to `Set Tiles` to replace the tree. Logic can also change a tile's color, remove a branch, clear the tree, or change the visible depth. Use `Set Focus` with a branch key or `Go Up` to navigate. `Tile Clicked` reports the key, label, value, and key path of a leaf tile.
- **Layouts** have adjustable spacing. In Grid, **Fixed** reserves an exact track size in logical pixels, and **Row span** and **Column span** join vacant cells. Stack layouts can align their children as a group when there is unused space. An item or nested layout can be shown or hidden from Logic.
- **Dock Widget** is available in **Palette → Layouts**. Drop it on any of the four highlighted sides of a layout. Drag its tab or its Inspector entry to move it, or drop a dock inside an existing one to create a nested dock. Set its title, initial side, share, visibility and whether it can be closed in Details. Dock panels can float and re-dock during Preview and in the standalone form. Logic can show or hide the panel with **Set Visible**, select it with **Activate**, and change its title with **Set Title**.

In Logic, drag a typed reference from **My Script → Form Controls** onto the graph or directly onto a compatible **Target** pin. Drag a wire from the reference to find operations for that type. References are provided by the form and cannot be assigned to. Pass them to a script function to reuse the same logic with different controls. Changing a control's display name preserves its connections. Existing form files containing per-control calls continue to run.

**Set Named Series** and **Set Named Slices** accept custom inputs under the node's **Details → Inputs**. Use the series or slice key as the pin name. Each line series accepts an array of numbers or an array of `ChartPoint` values. Each pie slice accepts a number. The given keys are updated together, and existing labels, colors and parent relationships are preserved. `ControlDashboard.flowui` demonstrates both batch nodes.

In a chart's **Details → Appearance**, set the title above or below the plot and align it to Start, Center or End. The legend can appear above, below or beside the plot. On a side legend, Start and End align the list to the top and bottom.

**Theme Color** and **Random Theme Color** return an RGB value as `#RRGGBB`, ready to connect to any Color input that accepts that format. Theme Color takes a zero-based index and wraps at the end of the active palette. Random Theme Color chooses a palette entry each time it is evaluated. A returned RGB value is fixed. Evaluate the node again after a theme change to get a color from the new palette.

**Bar Chart** is in **Palette → Charts**. In Details, set the bar layout and orientation, enter quoted category names separated by commas, and add series with initial values. In Logic, **Add Category** takes a category name and value together. Leave **Series** empty to use the first series or create one on an empty chart. Use **Set Categories** and **Set Series Values** for bulk updates. A series with more values than categories gets numbered categories for the extra values.

Charts expose **Get** nodes for series, categories, points, slices, and tiles. Connect their execution pins after the chart updates they should read. Point and category indices start at zero. Slice and tile counts include nested items. Get Slice Value and Get Tile Value take the item key and return its stored value.

Use the **Icon** picker in Details to give a Button, menu action, or submenu an SVG icon. The selected SVG is included in the form file. Use the **+** in a menu's Details heading to add an action, separator, or submenu.

Press Enter to commit a changed series or slice key. Keep keys stable when changing labels or updating data from Logic.

## Read a file with a FlowGraph plugin

Open `examples/FileDashboard.flowui` in Designer and click **Load Prices** in Preview, or open the same file in `flowgui`. The graph reads the included `prices.csv` with the FlowGraph FileSystem plugin. The **Form / Asset Path** node resolves the CSV path beside the form, so the example works from any working directory.

The build places FileSystem in `bin/plugins`. Designer, Preview, and `flowgui` also load compatible FlowGraph plugins from `FLOW_PLUGIN_PATH`. Keep the `plugins` directory beside the executable and use plugins built for the same FlowGraph ABI. The form records which plugins supply its logic nodes. `--check` and Preview report a missing required plugin before they run the form.

FlowGUI is licensed under GPL-3.0-only.
