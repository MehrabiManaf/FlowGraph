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

Select **Root Layout** and open **Details → Form theme** to choose **Colors** and **Style** independently. **Inherit** uses the host setting when the window opens. Preview and the standalone runner apply the saved appearance to the form. The design canvas keeps FlowStudio's theme.

## Build a nested layout

Open `examples/NestedDashboard.flowui` for a dashboard that uses Grid, Horizontal, and Vertical layouts. Drag a layout from the **Layouts** section onto the canvas, then drop controls or other layouts inside it. Layout names appear in **Inspector**. Drag an empty area of a nested layout to move it on the canvas. A line in horizontal and vertical layouts marks the insertion point.

In **Details**, edit the layout type, grid dimensions, and content margins. Layout margins apply inside the layout, around its children. Start and End follow the form's writing direction. **Form → Preview** (F5) and `flowgui` use the same layout rules.

The **Palette** groups draggable items into **Layouts**, **Controls**, and **Charts**. Each group can collapse. **Details** groups related properties, including alignment and sizing under **Slot** and graph entry points under **Events**.

### Size a control or nested layout

Select an item on the canvas or in **Inspector**. Drag a side grip to change one dimension, or the corner grip to change both. The canvas and **Details → Slot** preview the new size in logical pixels. Release to apply it or press **Esc** to cancel. Dragging the body still moves the control.

**Width** and **Height** work independently. For example, place a Pie Chart inside a Collapsible Panel and drag its bottom grip to 320 px. Leave Width on **Automatic** so it follows the panel. To make a button 40 px tall, choose **Fixed** for Height and enter 40.

| Mode | Behavior |
| --- | --- |
| Automatic | Keeps the control's default sizing. Buttons normally fit their text and charts use available space. |
| Fit to Content | Uses the preferred size of the content. |
| Fixed | Starts at the current size. Enter a dimension or drag a grip to change it. |
| Fill | Uses available space. In a horizontal layout, **Weight** distributes width. In a vertical layout it distributes height. |

Choose **Automatic** to release a single dimension. **Reset size** restores both defaults and clears size limits. It preserves alignment, outer margins and grid spans. Expand **Size limits** to enable individual minimum or maximum dimensions. **Outer margins** add space around just this item.

The **Grid Rows** and **Grid Columns** sections show each track's sizing and weight side by side. **Automatic** fits tracks whose items stay at their content size and grows tracks with expanding content. **Fit to Content** reserves the preferred content size when room permits. **Weighted** divides the space left after reserving content-sized tracks and gaps. Weights 1 and 3 produce one quarter and three quarters of that space when both tracks can meet their minimum sizes. A track that hits its minimum is held there and the other weighted tracks share the remaining space. For a grid, set weights on rows and columns. A fixed track can limit the visible size of its contents.

Select a button and choose **Edit Logic** on the **Clicked** row under **Events** to open its event graph. **File → Save** saves the form and its graph together. Press **F5** in either workspace to open or raise the current document's single Preview window. Designer attaches its debugger to Preview automatically. Set a breakpoint with **F9**, trigger the event in Preview, and use **F5** to continue or the **Debug** menu to step. Closing Preview or changing the form or graph ends the debug session. The standalone `flowgui` runner executes the form independently. Press **Refresh** twice in the dashboard to alternate the example chart data.

The Designer toolbar has commands to create, open, save, and preview a form, select the root layout, and delete the selected item. Select the root layout and use **Details → Timers → +** to add a named timer. Set its interval in milliseconds, choose **Repeat** for periodic work, and select **Start on open** to start automatically. Use **Timeout → Edit Logic** to add its event handler.

In Logic, drag the timer from **My Script → Form Controls** to a **Target** pin and use `Start`, `Stop`, `Set Active`, or `Set Interval`. `Start` counts from the beginning of the interval. `Set Active` can take a checkbox's `Checked` output directly. Timers are scheduled on the script worker, independently of redraws in Preview or the editor. An interval of 0 runs as soon as the worker is ready. Repeated Set Tile Value and Set Slice Value calls for the same path share a pending display update. Assigning the same label text, line edit text or checkbox state skips the UI dispatch. A repeated assignment to a single unchanged chart path also skips dispatch until another command could affect that path. Reads and ordered operations such as appends preserve their order. When the UI queue fills, the runtime defers further timeouts until it catches up. Each timer skips additional timeouts while its previous handler is queued or running, and closing the form stops its timers.

An interval of `0` makes a timer eligible on every pass of the script worker. A repeating timer fires again as soon as its previous invocation has finished, and a one-shot timer fires once on the next available pass.

Use **Application → Exit** in Logic to close the running form. For example, connect the **Clicked** event of a Close button to **Exit**. In FlowStudio, this ends the Preview session. The standalone `flowgui` runner returns the node's **Exit Code** to the operating system.

Select an item and press Delete on the canvas or in **Inspector**, or choose **Form → Delete Item**. Designer asks for confirmation when deleting a layout with children or when the selection has bindings in Logic. Its nodes and connections stay in Logic, where references to the deleted item report errors. Control events are registered as transient, and host events registered through the standard FlowGraph API remain permanent.

`flowgui --check FORM.flowui` loads the form and checks its graph without opening a window.

## Ask for a choice or a file

Find the following nodes under **UI → Dialogs** in Logic. The calling graph waits for a response while the application continues to process input. Closing a dialog without choosing a result follows **Cancelled**. Use **Failed** and **Error** to handle a dialog that could not open.

- **Show Message Box** continues through **OK**. **Ask Question** offers **Yes**, **No** and **Cancel**. The **Accepted** output is true for **OK** or **Yes**.
- **Open File Dialog**, **Save File Dialog** and **Select Folder Dialog** return **Path** on **Selected**. **Open Files Dialog** returns an array in **Paths**. Supply an initial directory or suggested save path in **Location**. File filters accept extensions such as `png;jpg`. The save dialog chooses a destination. Use a file operation to write the data.

For example, connect a button's **Clicked** event to **Ask Question**, connect **Yes** to **Select Folder Dialog**, then connect **Selected** to a label's **Set Text** using **Path** as its text.

## Configure controls and handle events

Drag **Collapsible Panel** from **Palette → Layouts** and place controls in its content layout. Set **Title** and **Initially expanded** in Details. In Logic, use **Set Title**, **Is Expanded**, **Set Expanded** or the **Toggled** event.

Drag **Scroll Area** from **Palette → Layouts** onto the canvas or into Inspector. Its content starts with a vertical layout and can hold controls and nested layouts. In Details, change its layout, spacing and margins. Under **Scrollbars**, set each axis to **As needed**, **Always** or **Never**. Vertical scrolling is on by default when the content exceeds the viewport.

Try [Trail Journal](examples/TrailJournal.flowui) to see these controls together. Press **F5**, drag the distance slider and switch between **Day** and **Night**. In Logic, follow the slider's **Value Changed** event to **Set Value** on the progress bar. Each radio button supplies its own image bytes. The example runs without external files.

Open `examples/ControlDashboard.flowui` in Designer. It uses a fixed toolbar row, a button spanning both columns, two named line series, and a donut chart. **Form → Root Layout → Events → Opened** opens the startup event. Preview fills the charts through Logic. Clicking a pie slice or a line point shows its label or series key in the button. Clicking the button restores the chart view.

- **Button** has editable text, an optional Inspector name, tooltip, initial visibility and enabled state. Appearance can follow the theme, use the accent or warning style, or use a custom `#RRGGBB` color. Use `Clicked` for activation and the advanced `Pressed` and `Released` events for input transitions. Logic can set text, visibility, enabled state and accent color. An empty accent color restores themed styling.
- **Label** displays text with optional wrapping, alignment, font size, and color. Logic can read or change the text and set its color.
- **Line Edit** accepts single-line input. Set its initial text, placeholder and **Echo mode** in Details. **Password** masks the input and **No echo** hides it. Use **Set Echo Mode** to switch at runtime. Logic receives the original text in all modes. Leave the initial text empty for passwords because the form file stores initial values in plain text. `Text Changed` reports user edits and `Submitted` reports the text when the user presses Enter. Logic can read or set the text, set the placeholder, and enable or disable the field.
- **Check Box** has a caption and an initial checked state. Logic can use `Is Checked` and `Set Checked`. `Toggled` reports the new checked state after user interaction. Logic setters update the controls without raising these user-input events.
- **Combo Box** has keyed items, an initial selection, and optional search. Configure the items in Details or use `Set Items` with labels and optional keys. `Selection Changed` returns the selected key and text. Use `Get Selected Key` and `Set Selected Key` in Logic.
- **Spin Box** accepts numbers with an initial value, range, step size and decimal precision. Logic can use `Get Value` and `Set Value`. `Value Changed` fires on user input.
- **Progress Bar** shows a value between Minimum and Maximum. Use **Show percentage** to toggle its label. Logic can change the range or value, read the endpoints, or get the percentage from 0 to 100.
- **Slider** supports horizontal and vertical input. Set **Step** to zero for continuous dragging. Arrow keys move one step, Page Up and Page Down move ten, and Home and End jump to the limits. The wheel adjusts a focused slider. Only user changes fire **Value Changed**.
- **Image** stores the selected PNG, JPEG or SVG in the form. **Fit** keeps the whole picture visible, **Cover** crops it to fill the available area, **Stretch** scales both axes independently and **Original size** uses the source dimensions. **Advanced** controls how the image is aligned in the available space. Use **Load Image** for a path on the running computer or **Set Image** for encoded file bytes. Both return whether the change succeeded and preserve the previous image on failure. **Clear Image**, **Has Image**, **Get Image Width** and **Get Image Height** operate on the current picture. The input limit is 32 MiB, with at most 8192 pixels per dimension and 33,554,432 pixels total.
- **Radio Button** selects one option at a time. With an empty **Group name**, options in the same layout share one choice, including across cells in a grid. Use a shared name to link options across layouts within the same form. Selecting a different option fires **Selected** on that option. Logic can use **Is Checked**, **Set Checked**, **Set Text** and **Set Enabled**.
- Under **Layouts**, **Spacer** takes spare room between controls. Give it a fixed size in **Slot** for a precise gap. Its guide appears only in Designer. **Separator** draws a line across the layout. Set **Orientation** to override the automatic direction or change **Thickness**.
- **Table View** has keyed columns defined in Details. Use `Add Row` or `Set Rows` with text values in column order. Short rows display empty cells. `Get Cell` and `Set Cell` take a zero-based row number and a column key. Enable **Editable cells** in Details to receive `Cell Edited` events.
- **Tab View** is in **Palette → Layouts**. Use **+** in Details → Pages to add pages, then drop controls and layouts onto each page or its Inspector entry. Click a tab to switch pages while designing. Choose **Initial tab** for runtime and use `Get Active Tab` or `Set Active Tab` with the page's ID in Logic.
- **Text Edit** accepts multiple lines and supports read-only mode and line numbers. Use `Append Line` for a log, or `Get Text` and `Set Text` for editable content.
- **List View** displays keyed items. Define initial items in Details or populate the list with `Set Items` and `Add Item`. Selection and activation report the item's key and text.
- **Tree View** displays keyed nodes with optional parents. Set the initial tree in Details or use `Add Node` in Logic. Supply an existing parent key for a child or leave it empty for a root. `Remove Node` removes the branch. Logic can expand a node or select it by key.
- **Menu Bar** is available in **Palette → Controls**. Use the menu bar's **+** button on the canvas to add a menu. Open a menu to add actions, submenus and separators, or click an item to edit its text. **Details → Menus** also exposes action keys and their enabled and checked states. **Details → Appearance → Show in title bar** moves the selected menu bar to the title bar in Preview and in the standalone form. **Action Triggered** reports the unique action key and checked state. Logic can use **Set Action Enabled** and **Set Action Checked**.
- **Layouts** have adjustable spacing. In Grid, **Fixed** reserves an exact track size in logical pixels, and **Row span** and **Column span** join vacant cells. Stack layouts can align their children as a group when there is unused space. An item or nested layout can be shown or hidden from Logic.
- **Dock Widget** is available in **Palette → Layouts**. Drop it on any of the four highlighted sides of a layout. Drag its tab or its Inspector entry to move it, or drop a dock inside an existing one to create a nested dock. Set its title, initial side, share, visibility and whether it can be closed in Details. Dock panels can float and re-dock during Preview and in the standalone form. Logic can show or hide the panel with **Set Visible**, select it with **Activate**, and change its title with **Set Title**.

In Logic, drag a typed reference from **My Script → Form Controls** onto the graph or directly onto a compatible **Target** pin. Drag a wire from the reference to find operations for that type. References are provided by the form and cannot be assigned to. Pass them to a script function to reuse the same logic with different controls. Changing a control's display name preserves its connections. Existing form files containing per-control calls continue to run.

## Work with charts

Open [Charts.flowui](examples/Charts.flowui) in FlowStudio and press **F5**, or run `flowgui FlowGUI/examples/Charts.flowui`. The dashboard uses a 250 ms timer to update a rolling Line Chart, stacked regional bars, a donut chart and a drillable TreeMap with simulated telemetry. Clear **Live updates** to stop the timer. Drag the **Regions** and **Distribution** tabs to float or re-dock them. Scroll within **Distribution** to reach the TreeMap.

| Chart | Start with | Use for bulk data |
| --- | --- | --- |
| **Line Chart** | `Add Point` appends one X/Y sample. `Set Series Values` uses sequential X values starting at zero. | `Points From Columns` builds points for `Set Points` and `Append Points`. |
| **Bar Chart** | `Append Bar` adds one value to a new category. `Append Category` adds a category with values for several series at once. `Set Bar Value` updates a bar at a zero-based category index. | `Set Categories` names categories in order. `Set Series Values` replaces a series and adds numbered categories for extra values. |
| **Pie Chart** | `Set Slice Value` adds or updates a slice. | `Make Slice` or `Slices From Columns` builds data for `Set Slices`. |
| **TreeMap** | `Set Tile Value` adds or updates a tile. | `Make Tile` or `Tiles From Columns` builds data for `Set Tiles`. |

Leave **Series** empty in data operations to use the first series. Setting data on a new series key creates it. Numeric arrays can contain integer or floating-point values. **Set Named Series**, **Set Named Slices** and **Set Named Tiles** accept custom inputs under the node's **Details → Inputs**. Use the item key as the pin name. Each Line series accepts an array of numbers or `ChartPoint` values. Existing labels, colors and parent relationships are preserved in named updates.

[Events.flowui](examples/Events.flowui) uses `Append Category` to add one stack per second. For the Reads, Writes, and Errors series, `Append Category("12:00:00", [80, 32, 3])` supplies one value per series in **Get Series Keys** order. Missing values are zero. **Visible categories** sets the number of recent categories to follow, and **History capacity** sets how many to keep. A value of zero shows all categories or keeps all history, respectively.

In **Details → Advanced**, set **Top slices** or **Top tiles** to group smaller siblings under **Others**. The default of zero shows every item. For example, a count of ten keeps the ten largest and groups the rest when at least two would be combined. **Set Top Slices** and **Set Top Tiles** change the display at runtime. The original keys, values and totals remain available in Logic.

For nested Pie or TreeMap data, increase **Path Levels** in the node's Details. For example, `Set Slice Value(Cat1, Cat2, 20)` adds or updates Cat2 inside Cat1. The column builders accept optional label and parent-key arrays. Keys identify items in Logic independently of their labels.

The **Get** nodes read the chart after preceding updates. Point and category indices start at zero. Slice and tile counts include nested items. **Get Slice Value** and **Get Tile Value** return the stored value. **Get Slice Total** and **Get Tile Total** sum the nonnegative leaf values of a branch. Leave **Key** empty to get the total for the entire chart.

Pie and TreeMap both support color changes, branch removal, and clearing their data. Use **Set Focus**, **Go Up**, and **Get Focus Path** for drill-down. A user's navigation raises **Drill Changed** with the path of keys. Slice and tile clicks also include that path. Bar clicks provide the series, category name and index, and value.

In a chart's **Details → Appearance**, set the title above or below the plot and align it to Start, Center or End. The legend can appear above, below or beside the plot. On a side legend, Start and End align the list to the top and bottom.

**Theme Color** and **Random Theme Color** return an RGB value as `#RRGGBB`, ready to connect to any Color input that accepts that format. Theme Color takes a zero-based index and wraps at the end of the active palette. Random Theme Color chooses a palette entry each time it is evaluated. A returned RGB value is fixed. Evaluate the node again after a theme change to get a color from the new palette.

For Bar Chart, enter quoted category names separated by commas in Details. Bar layout can be grouped, stacked or percent, with horizontal or vertical bars. Line Chart offers numeric or time X values, fitted or manual Y ranges, a live view window, and a second axis. Configure its rendering mode, markers and initial values under **Series**.

Use the **Icon** picker in Details to give a Button, menu action, or submenu an SVG icon. The selected SVG is included in the form file. Use the **+** in a menu's Details heading to add an action, separator, or submenu.

Press Enter to commit a changed series or slice key. Keep keys stable when changing labels or updating data from Logic.

## Read a file with a FlowGraph plugin

Open `examples/FileDashboard.flowui` in Designer and click **Load Prices** in Preview, or open the same file in `flowgui`. The graph reads the included `prices.csv` with the FlowGraph FileSystem plugin. The **Form / Asset Path** node resolves the CSV path beside the form, so the example works from any working directory.

The build places FileSystem in `bin/plugins`. Designer, Preview, and `flowgui` also load compatible FlowGraph plugins from `FLOW_PLUGIN_PATH`. Keep the `plugins` directory beside the executable and use plugins built for the same FlowGraph ABI. The form records which plugins supply its logic nodes. `--check` and Preview report a missing required plugin before they run the form.

FlowGUI is licensed under GPL-3.0-only.
