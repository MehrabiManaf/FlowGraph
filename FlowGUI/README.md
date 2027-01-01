# FlowGUI

FlowGUI designs GLWidgets interfaces and runs their event handlers as FlowGraph scripts.

- Open a **FlowGUI Form** in FlowStudio's Project Browser. **Form Designer** edits the form, and **Logic** hosts the FlowGraph graph editor. Drag either tab out of the title bar to float it. Drag the tab back or close its separate window to rejoin the two tabs.
- **Edit → Undo** and **Redo** (Ctrl+Z and Ctrl+Y) follow one timeline across Designer and Logic. Importing a form and its graphs is a single step. Right-click an action in **Project → Actions** to remove it once its references have been removed.
- **flowgui** opens the startup form of a saved `.flowui` project. It shares its form loader, control catalog and execution engine with Designer Preview.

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

Choose **FlowGUI Form** in the Project Browser or **File → New Project** in the Designer to start with an empty Vertical Layout. Drag a control or layout from **Palette** onto the canvas or into **Inspector**. To move an existing item, drag it from either view. In Inspector, aim at the middle of a layout row to place the item inside, or at a row edge to place it before or after that row. Dropping into a grid uses the first available cell that fits the item. Drop on another item in the same grid to swap compatible cells. Select an item in **Inspector** or on the canvas to edit its **Property** and **Value** columns in **Details**.

Select **Root Layout** and open **Details → Form theme** to choose **Colors** and **Style** independently. **Inherit** follows the host setting. The canvas and selected tab follow the active form’s appearance. The tab bar, inactive tabs and surrounding panels keep the Designer theme. Preview and the standalone runner use the saved settings. Charts stay still while you edit and animate normally in Preview.

Under **Root Layout → Window size**, turn on **Fixed size** to set the window width and height in logical pixels, including the title bar. The canvas shows the window at that size and scrolls when it does not fit. The startup window and windows opened by **Open Form** cannot be resized or maximized with this option enabled. By default, windows are resizable. A **Custom Dialog** uses these dimensions for its content inside the dialog controls. Embedded forms use their layout slot.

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

For an embedded form, select the instance in the host form and use **Details → Slot**. Each instance has its own settings. **Automatic** lets the container expand. In [Guest List](examples/Components/GuestList.flowui), both guest cards use **Fill** for width and **Fit to Content** for height. Changing one card to **Fixed** or **Fill** changes only its slot. The child layout arranges the controls inside the allotted space.

Choose **Automatic** to release a single dimension. Use **Reset slot** in the **Slot** header to restore the default size, limits, alignment, stretch, margins and grid spans. It keeps the item in its cell and preserves its visibility. Expand **Size limits** to enable individual minimum or maximum dimensions. **Outer margins** add space around just this item.

The **Grid Rows** and **Grid Columns** sections show each track's sizing and weight side by side. **Automatic** fits tracks whose items stay at their content size and grows tracks with expanding content. **Fit to Content** reserves the preferred content size when room permits. **Weighted** divides the space left after reserving content-sized tracks and gaps. Weights 1 and 3 produce one quarter and three quarters of that space when both tracks can meet their minimum sizes. A track that hits its minimum is held there and the other weighted tracks share the remaining space. For a grid, set weights on rows and columns. A fixed track can limit the visible size of its contents.

Select a button and choose **Edit Logic** on the **Clicked** row under **Events**. All forms share one **Logic** workspace. Create a variable or function once and use it from any form's event. Switching Designer tabs keeps the graph, watches and breakpoints open. **File → Save** stores the application and all its forms together. Press **F5** to launch the startup form with the debugger attached. Use **Form → Preview Current Form** to start from a different form. Set a breakpoint with **F9**, trigger the event in Preview, and use **F5** to continue or the **Debug** menu to step. The same debugger follows events in embedded forms, dialogs and other project windows. The standalone `flowgui` runner executes the application independently.

The Designer toolbar has commands to create, open, save, and preview a form, select the root layout, and delete the selected item. Select the root layout and use **Details → Timers → +** to add a named timer. Set its interval in milliseconds, choose **Repeat** for periodic work, and select **Start on open** to start automatically. Use **Timeout → Edit Logic** to add its event handler.

In Logic, drag the timer from **My Script → Form Controls** to a **Target** pin and use `Start`, `Stop`, `Set Active`, or `Set Interval`. `Start` counts from the beginning of the interval. `Set Active` can take a checkbox's `Checked` output directly. Timers are scheduled on the script worker, independently of redraws in Preview or the editor. An interval of 0 runs as soon as the worker is ready. Repeated Set Tile Value and Set Slice Value calls for the same path share a pending display update. Assigning the same label text, line edit text or checkbox state skips the UI dispatch. A repeated assignment to a single unchanged chart path also skips dispatch until another command could affect that path. Reads and ordered operations such as appends preserve their order. When the UI queue fills, the runtime defers further timeouts until it catches up. Each timer skips additional timeouts while its previous handler is queued or running, and closing the form stops its timers.

An interval of `0` makes a timer eligible on every pass of the script worker. A repeating timer fires again as soon as its previous invocation has finished, and a one-shot timer fires once on the next available pass.

Use **Application → Close Form** and leave **Form** set to **Current Form** to close the instance running this event and end the event. Select another form to request that its most recently opened window close and continue through **Then**. If that form has no open window, **Then** still runs.

Closing the startup window leaves the other forms running. Shared actions then use the oldest remaining window. The application ends when its last window closes or when Logic calls **Exit**.

Use **Application → Exit** to stop the entire application from any form, including a custom dialog. It closes all project windows and stops pending events and timers. The standalone runner returns **Exit Code** to the operating system. In FlowStudio, only Preview ends and the editor stays open.

Select an item and press Delete on the canvas or in **Inspector**, or choose **Form → Delete Item**. Designer asks for confirmation when deleting a layout with children or when the selection has bindings in Logic. Its nodes and connections stay in Logic, where references to the deleted item report errors. Control events are registered as transient, and host events registered through the standard FlowGraph API remain permanent.

`flowgui --check FORM.flowui` loads the form and checks its graph without opening a window.

## Ask for a choice or a file

Find the following nodes under **UI → Dialogs** in Logic. The calling graph waits for a response while the application continues to process input. Closing a dialog without choosing a result follows **Cancelled**. Use **Failed** and **Error** to handle a dialog that could not open.

- **Show Message Box** continues through **OK**. **Ask Question** offers **Yes**, **No** and **Cancel**. The **Accepted** output is true for **OK** or **Yes**.
- **Open File Dialog**, **Save File Dialog** and **Select Folder Dialog** return **Path** on **Selected**. **Open Files Dialog** returns an array in **Paths**. Supply an initial directory or suggested save path in **Location**. File filters accept extensions such as `png;jpg`. The save dialog chooses a destination. Use a file operation to write the data.

For example, connect a button's **Clicked** event to **Ask Question**, connect **Yes** to **Select Folder Dialog**, then connect **Selected** to a label's **Set Text** using **Path** as its text.

## Find a control or property

Each search field filters its own panel. Clear the field with Escape or the × button.

- **Palette** groups controls by purpose. Find a control by its English or translated name, or search for a whole category such as **Indicators**. The old names **Search Field** and **Stacked Widget** lead to **Line Edit** and **Tab View**.
- **Inspector** matches names, IDs, titles and types and keeps the ancestors of matching items visible. Clear the filter to return to the previous tree.
- **Details** matches property and event names. Matching sections open temporarily, even when nested or under **Advanced**. The filter stays active when selecting another control.

## Configure controls and handle events

Drag **Collapsible Panel** from **Palette → Containers** and place controls in its content layout. Set **Title** and **Initially expanded** in Details. In Logic, use **Set Title**, **Is Expanded**, **Set Expanded** or the **Toggled** event.

Drag **Scroll Area** from **Palette → Containers** onto the canvas or into Inspector. Its content starts with a vertical layout and can hold controls and nested layouts. In Details, change its layout, spacing and margins. Under **Scrollbars**, set each axis to **As needed**, **Always** or **Never**. Vertical scrolling is on by default when the content exceeds the viewport.

Try [Trail Journal](examples/TrailJournal.flowui) to see these controls together. Press **F5**, drag the distance slider and switch between **Day** and **Night**. In Logic, follow the slider's **Value Changed** event to **Set Value** on the progress bar. Each radio button supplies its own image bytes. The example runs without external files.

Open `examples/ControlDashboard.flowui` in Designer. It uses a fixed toolbar row, a button spanning both columns, two named line series, and a donut chart. **Form → Root Layout → Events → Opened** opens the startup event. Preview fills the charts through Logic. Clicking a pie slice or a line point shows its label or series key in the button. Clicking the button restores the chart view.

- **Button** has editable text, an optional Inspector name, tooltip, initial visibility and enabled state. Appearance can follow the theme, use the accent or warning style, or use a custom `#RRGGBB` color. Use `Clicked` for activation and the advanced `Pressed` and `Released` events for input transitions. Logic can set text, visibility, enabled state and accent color. An empty accent color restores themed styling.
- **Label** displays text with optional wrapping, alignment, font size, and color. Logic can read or change the text and set its color.
- **Portable fonts** are available on controls with a Font setting. Use the folder button in **Details → Appearance → Font** to embed a font file in the project. Its bytes travel with the form. A path typed in the font dialog still requires the file on the target computer. See [text formatting](../Docs/TextAndFormRoadmap.md#mixing-styles-on-one-line) for collection faces and reset behavior.
- **Line Edit** accepts single-line input. Set its initial text, placeholder and **Echo mode** in Details. **Password** masks the input and **No echo** hides it. Use **Set Echo Mode** to switch at runtime. Logic receives the original text in all modes. Leave the initial text empty for passwords because the form file stores initial values in plain text. `Text Changed` reports user edits and `Submitted` reports the text when the user presses Enter. Logic can read or set the text, set the placeholder, and enable or disable the field.
- **Check Box** has a caption and an initial checked state. Logic can use `Is Checked` and `Set Checked`. `Toggled` reports the new checked state after user interaction. Logic setters update the controls without raising these user-input events.
- **Combo Box** has keyed items, an initial selection, and optional search. Configure the items in Details or use `Set Items` with labels and optional keys. `Selection Changed` returns the selected key and text. Use `Get Selected Key` and `Set Selected Key` in Logic.
- **Spin Box** accepts numbers with an initial value, range, step size and decimal precision. Logic can use `Get Value` and `Set Value`. `Value Changed` fires on user input.
- **Progress Bar** shows a value between Minimum and Maximum. Use **Show percentage** to toggle its label. Logic can change the range or value, read the endpoints, or get the percentage from 0 to 100.
- **Slider** supports horizontal and vertical input. Set **Step** to zero for continuous dragging. Arrow keys move one step, Page Up and Page Down move ten, and Home and End jump to the limits. The wheel adjusts a focused slider. Only user changes fire **Value Changed**.
- **Image View** embeds the selected PNG, JPEG or SVG in the form. **Fit** keeps the whole picture visible, **Cover** crops it to fill the available area, **Stretch** scales each axis independently and **Original size** uses the source dimensions. Choose alignment under **Advanced**. In Logic, use **Set Image** to display an Image. The view accepts up to 8192 pixels per side and 33,554,432 pixels total. Embedded source files can be up to 32 MiB.
- **Radio Button** selects one option at a time. With an empty **Group name**, options in the same layout share one choice, including across cells in a grid. Use a shared name to link options across layouts within the same form. Selecting a different option fires **Selected** on that option. Logic can use **Is Checked**, **Set Checked**, **Set Text** and **Set Enabled**.
- Under **Layouts**, **Spacer** takes spare room between controls. Give it a fixed size in **Slot** for a precise gap. Its guide appears only in Designer. **Separator** draws a line across the layout. Set **Orientation** to override the automatic direction or change **Thickness**.
- **Table View** has keyed columns defined in Details. Use `Add Row` or `Set Rows` with text values in column order. Short rows display empty cells. `Get Cell` and `Set Cell` take a zero-based row number and a column key. Enable **Editable cells** in Details to receive `Cell Edited` events.
- **Tab View** is in **Palette → Containers**. Use **+** in Details → Pages to add pages, then drop controls and layouts onto each page or its Inspector entry. Click a tab to switch pages while designing. Choose **Initial tab** for runtime and use `Get Active Tab` or `Set Active Tab` with the page's ID in Logic.
- **Text Edit** accepts multiple lines and supports read-only mode and line numbers. Use `Append Line` for a log and `Append Text Block` for inline formatting. Copy and paste between Text Edits in the same application preserves inline formatting. Other applications and `Get Text` receive plain text. `Set Text` clears formatting.
  In **Details → Appearance → Initial text**, type directly or open **Format text…**. Select a phrase to change its font, text color or background. With no selection the tools affect the whole document. **Clear formatting** restores the control defaults. **Apply** saves the draft to the form and **Cancel** discards it. See [Inline Text](examples/InlineText.flowui) for a styled heading followed by text appended from Logic.

  **Text alignment** and **Text direction** are available on Label, Button, Line Edit (including search mode) and Text Edit. Choose **Auto** and **Start** to put Persian paragraphs on the right and English paragraphs on the left. **Left** and **Right** keep the same physical edge in either language. **Advanced → Vertical text alignment** places the text at the top, center or bottom when space permits. Logic can change these settings through **Set Text Direction** and **Set Text Alignment**. Its optional **Vertical** pin defaults to **Keep**.

  For a long Label or Button caption, choose **Text overflow** in Details or call **Set Text Overflow** in Logic. **Clip** keeps the original layout and cuts off text outside the control. **Ellipsis** shortens a caption to one line. **Wrap** uses multiple lines and puts an ellipsis on the last line when space runs out. Hover over the shortened caption to read the full text. A custom tooltip takes priority.

  To keep a button at most two lines high, choose **Wrap** and set **Advanced → Max lines** to **2**. Leave the slot height automatic so the button can grow. Zero allows as many lines as the available height permits. Existing Label graphs can still use **Set Wrap Text** and **Set Elide**. Use **Set Text Overflow** for new graphs.

  On Label, Button and Text Edit, choose **Advanced → Line spacing** or call **Set Line Spacing** in Logic. A multiplier of **1** keeps the natural line height. Try **1.5** for long passages or **2** for double spacing. Each visual line uses its own font metrics, including wrapped lines and lines with mixed font sizes. Values are limited to **0.8–4**. Very tight spacing may cause tall accents to overlap.

  Use **Advanced → Letter spacing** or **Set Letter Spacing** on Label, Button, Line Edit (including search) and Text Edit. Try **1** for slightly wider lettering or **−0.5** for tighter spacing. Values range from −4 to 32 device-independent pixels. Zero restores normal font spacing. Narrow letters limit tightening to keep the caret accessible. Joined Persian letters stay connected.
- **List View** displays keyed items. Define initial items in Details or populate the list with `Set Items` and `Add Item`. Selection and activation report the item's key and text.
- **Tree View** displays keyed nodes with optional parents. Set the initial tree in Details or use `Add Node` in Logic. Supply an existing parent key for a child or leave it empty for a root. `Remove Node` removes the branch. Logic can expand a node or select it by key.
- **Forms in views**. Choose a project form in **Advanced → Form** on `Add Item`, `Add Node` or `Set Cell`. The form receives the item through `Get Item Context` and can use `Send to Parent` to report actions. See [Download Queue](examples/DownloadQueue.flowui) and the [item state and event guide](../Docs/TextAndFormRoadmap.md#forms-in-lists-trees-and-tables).
- **Menu Bar** is available in **Palette → Controls**. Use the menu bar's **+** button on the canvas to add a menu. Open a menu to add an existing project action, create a new action, or insert a submenu or separator. Click a shared action to edit its definition in Details. **Details → Appearance → Show in title bar** moves the selected menu bar to the title bar in Preview and in the standalone form. Older local entries keep their own **Action Triggered** event and key-based setters.
- **Layouts** have adjustable spacing. In Grid, **Fixed** reserves an exact track size in logical pixels, and **Row span** and **Column span** join vacant cells. Stack layouts can align their children as a group when there is unused space. An item or nested layout can be shown or hidden from Logic.
- **Dock Widget** is available in **Palette → Containers**. Drop it on any of the four highlighted sides of a layout. Drag its tab or its Inspector entry to move it, or drop a dock inside an existing one to create a nested dock. Set its title, initial side, share, visibility and whether it can be closed in Details. Dock panels can float and re-dock during Preview and in the standalone form. Logic can show or hide the panel with **Set Visible**, select it with **Activate**, and change its title with **Set Title**.

In Logic, drag a typed reference from **My Script → Form Controls** onto the graph or directly onto a compatible **Target** pin. Drag a wire from the reference to find operations for that type. References are provided by the form and cannot be assigned to. Pass them to a script function to reuse the same logic with different controls. Changing a control's display name preserves its connections. Existing form files containing per-control calls continue to run.

### Share an image between Logic, plugins and forms

To open a file at runtime, connect **Graphics → Load Image** to **Image View → Set Image**. If you have encoded file bytes instead, use **Decode Image**. The **Failed** branch carries a diagnostic in **Error**. Any plugin can supply an Image, and a form can show its embedded artwork without Graphics.

**Set Image** returns immediately. When the script sends several images before the view handles them, the newest pending image replaces the earlier ones. **Clear Image** participates in the same ordering. **Has Image** and **Get Image** wait for preceding changes. Use **Get Image** to share the current source snapshot with another view or plugin. Use the Image's **Get Width** and **Get Height** to inspect its dimensions. View alignment and cropping do not affect that snapshot.

For a recording or analysis task, pass every source image directly to the processing nodes. A preview can skip intermediate images. See the [Graphics guide](../Plugins/Graphics/README.md) for the shared pixel format and plugin API.

## Work with charts

Open [Charts.flowui](examples/Charts.flowui) in FlowStudio and press **F5**, or run `flowgui FlowGUI/examples/Charts.flowui`. The dashboard uses a 250 ms timer to update a rolling Line Chart, stacked regional bars, a donut chart and a drillable TreeMap with simulated telemetry. Clear **Live updates** to stop the timer. Drag the **Regions** and **Distribution** tabs to float or re-dock them. Scroll within **Distribution** to reach the TreeMap.

| Chart | Start with | Use for bulk data |
| --- | --- | --- |
| **Line Chart** | `Add Point` accepts a `Point2D`. Use **Split Pin** to wire X and Y independently. `Set Series Values` uses sequential X values starting at zero. | `Points From Columns` builds points for `Set Points` and `Append Points`. |
| **Bar Chart** | `Append Bar` adds one value to a new category. `Append Category` adds a category with values for several series at once. `Set Bar Value` updates a bar at a zero-based category index. | `Set Categories` names categories in order. `Set Series Values` replaces a series and adds numbered categories for extra values. |
| **Pie Chart** | `Set Slice Value` adds or updates a slice. | `Set Slices` accepts an array of `ChartItem` values. |
| **TreeMap** | `Set Tile Value` adds or updates a tile. | `Set Tiles` accepts the same array. |

Open [SharedCharts.flowui](examples/SharedCharts.flowui) and drag the slider to see the same storage data in both charts. The graph connects **Get Slices → Set Tiles** when the form opens and after each change. **Get Tiles → Set Slices** works in the other direction. Each read takes an independent snapshot of all items, including branches outside the current view and items grouped under **Others**.

To build the data in Logic, use **Make Chart Item** with **Make Array**, or **Chart Items From Columns** for a batch. Each item has a unique key, a label, a value, a color and a parent key. Leave the parent empty for root items. A blank label uses the key. Older forms upgrade their slice and tile types and connections when opened. Searching for **Make Slice** or **Make Tile** finds the shared builder.

Leave **Series** empty in data operations to use the first series. Setting data on a new series key creates it. Numeric arrays can contain integer or floating-point values. **Set Named Series**, **Set Named Slices** and **Set Named Tiles** accept custom inputs under the node's **Details → Inputs**. Use the item key as the pin name. Each Line series accepts an array of numbers or `Point2D` values. Existing labels, colors and parent relationships are preserved in named updates.

[Events.flowui](examples/Events.flowui) uses `Append Category` to add one stack per second. For the Reads, Writes, and Errors series, `Append Category("12:00:00", [80, 32, 3])` supplies one value per series in **Get Series Keys** order. Missing values are zero. **Visible categories** sets the number of recent categories to follow, and **History capacity** sets how many to keep. A value of zero shows all categories or keeps all history, respectively.

In **Details → Advanced**, set **Top slices** or **Top tiles** to group smaller siblings under **Others**. The default of zero shows every item. For example, a count of ten keeps the ten largest and groups the rest when at least two would be combined. **Set Top Slices** and **Set Top Tiles** change the display at runtime. The original keys, values and totals remain available in Logic.

For nested Pie or TreeMap data, increase **Path Levels** in the node's Details. For example, `Set Slice Value(Cat1, Cat2, 20)` adds or updates Cat2 inside Cat1. The column builders accept optional label and parent-key arrays. Keys identify items in Logic independently of their labels.

The **Get** nodes read the chart after preceding updates. Point and category indices start at zero. Slice and tile counts include nested items. **Get Slice Value** and **Get Tile Value** return the stored value. **Get Slice Total** and **Get Tile Total** sum the nonnegative leaf values of a branch. Leave **Key** empty to get the total for the entire chart.

Pie and TreeMap both support color changes, branch removal, and clearing their data. Use **Set Focus**, **Go Up**, and **Get Focus Path** for drill-down. A user's navigation raises **Drill Changed** with the path of keys. Slice and tile clicks also include that path. Bar clicks provide the series, category name and index, and value.

In a chart's **Details → Appearance**, set the title above or below the plot and align it to Start, Center or End. The legend can appear above, below or beside the plot. On a side legend, Start and End align the list to the top and bottom.

In Details, click the swatch beside a color field to pick a color. You can still type a hex code, clear the field for automatic color, or enter a palette reference such as `theme:0` where supported. In Logic, click the swatch beside any unconnected **Color** pin, including **Border Color** and **Background**. To recolor a comment, right-click its header and choose **Comment Color...**.

**Theme Color** and **Random Theme Color** return a shared **Color** value. Connect it directly to a chart, control or Graphics drawing node. Theme Color takes a zero-based index and wraps at the end of the active palette. Random Theme Color chooses a palette entry each time it is evaluated. A returned RGB value is fixed. Evaluate the node again after a theme change to get a color from the new palette.

For Bar Chart, enter quoted category names separated by commas in Details. Bar layout can be grouped, stacked or percent, with horizontal or vertical bars. Line Chart offers numeric or time X values, fitted or manual Y ranges, a live view window, and a second axis. Configure its rendering mode, markers and initial values under **Series**.

Use the **Icon** picker in Details to give a Button, menu action, or submenu an SVG icon. The selected SVG is included in the form file. Use the **+** in a menu's Details heading to add an action, separator, or submenu.

Press Enter to commit a changed series or slice key. Keep keys stable when changing labels or updating data from Logic.

## Build a desktop dashboard

Open [Signal Desk](examples/SignalDesk.flowui) and press **F5**. Drag the slider to change the gauge and append samples. Use **View → History**, the **History** toolbar button or the search field’s context menu to switch pages. All three invoke the same action. Press **Ctrl+1** for Monitor or **Ctrl+2** for History.

- Enable **Search mode** on **Line Edit** for a magnifier and a clear button. The control raises **Text Changed** while typing or clearing, and **Submitted** on Enter. Use **Get Text**, **Set Text**, **Clear** and **Focus** from Logic. Programmatic changes are silent.
- **Splitter** starts with two independent panes. Add more with **+** under **Panes**. Drag a divider in Designer to save the proportions, or specify relative weights. Double-click to split the adjacent pair equally. In Logic, **Set Pane Share** takes a zero-based pane index and a percentage. **Resized** fires when the user finishes changing the split.
- **Group Box** frames a nested layout. Turn off **Show title** for a plain frame. **Overlay** puts its children in the same area in Inspector order. The last child appears on top. Adjust each child’s Slot alignment, margins and size to position it.
- Turn off **Show tabs** on **Tab View** for a stacked widget. Designer keeps its tabs for editing. Select an initial page and use **Set Active Tab** with a page ID to switch at runtime. The other pages keep their state.
- **Project → Actions → +** defines one action for the entire application. Select it to edit its caption, SVG icon, tooltip, shortcut, initial visibility, enabled state and check behavior in Details. Choose **Triggered → Edit Logic** to handle it once. The **Checked** pin contains the state after the click.
- Choose an existing action from the **+** menu on a toolbar or inside a menu. A control’s **Context Menu** section lists the same actions. Changing the action in Logic with **Set Enabled**, **Set Visible**, **Set Text**, **Set Tooltip** or **Set Checked** affects all forms. **Trigger** runs the action, while **Set Checked** only updates its state.
- Shortcuts such as `Ctrl+S` and `F5` work across form windows. A shortcut must be unique in its project. Hidden or disabled actions ignore shortcuts. To remove an action, first remove its uses in forms and Logic.
- **Toolbar** accepts actions and separators. By default it occupies a regular layout slot. Use **Vertical** and **Show text** to control presentation. Enable **Dockable** to give it a movable panel in its containing layout. Choose **Initial side** and whether to **Hide tab bar**. The dock determines the orientation. After creating shared actions, select a control and enable any of them under **Context Menu** to open them on right-click.
- **Status Bar** shows its **Idle text** between temporary messages. **Show Message** uses milliseconds, with zero keeping the message until **Clear Message**. The **Show Notification** node displays a nonblocking message over the form. A new message replaces the previous one and an empty message clears it.

## Edit values and plot samples

- **Date Edit** and **Time Edit** use year/month/day and 24-hour hour/minute/second fields. Changing the year or month adjusts the last valid day, including leap years. **Set Date** and **Set Time** reject invalid values. The user events return each part as an integer. Disable **Show seconds** to display hours and minutes only.
- **Color Picker** opens a color wheel with RGB, HSV, alpha, hex entry and theme swatches. Click the original color to restore it, **Apply** to save your choice or **Cancel** to discard. Turn off **Show hex code** to display just the swatch. Its **Color Changed** event and **Get Color** return **Color**. The hex representation is `#RRGGBB` for opaque colors and `#RRGGBBAA` for translucent colors.
- **Gauge** displays a value with configurable limits, sweep, thickness, unit and needle. Under **Advanced**, disable **Automatic start angle** to set the starting angle in clockwise degrees from the right. Multiple value writes before the UI catches up are combined, and a read observes preceding writes. **Sparkline** keeps a compact line or column history. **Append Value** respects its point limit. Zero keeps the entire history.
- **Scatter Chart** and **Histogram** use keyed series. Leave the key blank for the first series. Appending to a new key adds a series. Scatter’s initial values use sequential X coordinates starting at zero. Use **Set Points**, **Append Point** or **Append Bubble** for explicit coordinates. Histograms support automatic bins, percentages, cumulative counts, mean and quantile queries.
- **Heat Map** accepts row names and values ordered one column at a time. **Append Column** adds a sample across the rows. **Set Cell** changes a single existing cell. When history is capped, column indices still count from the first column ever added. Use **Get First Column** to find the oldest one still available.

## Compose forms

Open [Ticket Desks](examples/TicketDesks.flowui) and press **F5**. Issue a ticket, open another desk and issue one there. The desks show their own last ticket, while the numbers follow one sequence. Set a breakpoint in **NextTicket** and watch **Count** as you switch between windows.

Open [Workspace](examples/Components/Workspace.flowui) and press **F5**. Click the grid to place a point, then click **Send selection** to update the parent's status bar. **Clear point** sends a message back to the embedded form. Open the same form as a dialog or a second window with the other two buttons.

1. In **Project → Forms**, use **+** to create a form, or choose **File → Import Form**. Click a row to open a Designer tab. Right-click it to rename, duplicate, export, delete or choose the startup form. The star marks the form opened by **F5** and `flowgui`.
2. Drag a form from Project onto a layout or the Inspector. Designer renders its controls without starting scripts or timers. Select the embedded form and use **Details → Form** to change the definition it uses. Each running copy has its own controls and timers. All copies share application variables. An event addresses controls in its own copy first. For another form, it addresses the most recently opened live copy.
3. Select the embedded form, open **Details → Control events**, choose a control, and click **Edit Logic** beside an event. Each copy has its own handlers. The event passes its usual values and, for forms in the same project, a **Sender** output. Wire **Sender** to **Target** to update the exact control that raised the event. The embedded form also keeps its own handlers. Try [Guest List](examples/Components/GuestList.flowui), which embeds the same guest card twice.
4. Handle **Form → Message** in the child to receive text from **Send Message** on the embedded target. **Send to Parent** triggers the target's **Message** event. **Close Form** stops that instance and reports its code through **Exited**.
5. Choose a form on the **Form** input of **Open Form** or **Show Custom Dialog**. Child windows send messages to **Form → Message** in the parent. **Open Form** continues through **Opened** and returns an **Instance**. Store it in a variable or connect it to **Send Message**, **Is Open**, or **Close Instance**. These nodes address one window even if the same form is open twice. **Send Message** triggers **Form → Message** in the target. A closed instance ignores new messages and close requests. In the child form’s root **Details → Events**, use **Closed** to handle the close in the opening form. The event receives the closed **Instance** and its **Exit Code**. The title-bar close button returns zero. If the opener has closed, the oldest remaining window receives the event. Closing the last window ends the session. **Show Custom Dialog** waits for **Accepted** or **Cancelled** instead. In the dialog, **Close Form** with zero accepts and any other code cancels.
6. **Save** writes a single application script and the form layouts into one `.flowui` file. Export includes the shared script and the forms required by that script or the selected layout. Import remaps form references and renames conflicting variables, functions and types. External plugins and any files opened explicitly by scripts still need to be deployed. Run `flowgui --check MyProject.flowui` to validate the application and catch circular embedding.

## Draw on a Canvas or create an Image

Try [Signal Board](examples/SignalBoard.flowui) in FlowStudio with the Graphics plugin. Click in the left pane to move the beacon. The right pane shows a snapshot made with **Snapshot → Set Image**. Pan or zoom the canvas to see which parts belong to the view.

[Draw Badge](examples/DrawBadge.flow) uses the same drawing nodes without a window. Run `flow FlowGUI/examples/DrawBadge.flow` from the repository root to write `Badge.png` in the current working directory.

1. Drag the Canvas from Form Controls and connect it directly to the **Target** of **Draw Line**, **Draw Rectangle**, **Draw Ellipse**, **Draw Polyline**, **Draw Polygon** or **Draw Image**. These nodes share the **Painter** interface. The origin is at the top left and Y increases downwards.
2. Leave **Key** empty to append a shape. Reuse a key to replace an existing shape in its original layer. Use **Remove Shape** to delete one named item or **Clear** to clear all marks. **Set Background Image** and **Clear Background** control the separate background.
3. **Pressed** and **Context Requested** provide **Position** in canvas coordinates. Connect it to **Make Rect From Center** and use equal radii for a circle. Connect the resulting **Bounds** to **Draw Ellipse**. Use **Reset View** to restore the initial zoom and position.
4. **Snapshot** captures the background and shapes, excluding the grid, pan and zoom. Choose an output Size. **Export SVG** produces vector markup.
5. The same nodes work on an image between **Begin Drawing** and **End Drawing**. See the [Graphics guide](../Plugins/Graphics/README.md) for image ownership and pin editing.

### Distribute controls with a plugin

A package can provide shared logic, optional GUI-only nodes, and reusable forms. The [Signal example](examples/SignalPlugin) has this layout on Windows. Use the same names with the platform library extension on Linux and macOS.

~~~text
plugins/
  Signal.dll
  Signal.controls/
    SignalUI.dll
    Meter.flowui
~~~

- **Flow Script and Form Logic** load the top-level module. Define the shared types and processing nodes here with `FG_PLUGIN`. Keep this module independent of windowing libraries.
- **Form Logic, Preview and flowgui** also load the optional companion named `<name>.controls/<name>UI` with the platform extension, after the shared modules and built-in form nodes. It uses the same `FG_PLUGIN` entry point and ABI checks. Keep other dependencies out of the top-level plugin directory. Point `FLOW_PLUGIN_PATH` at the parent directory containing the shared module.
- **Designer** lists sibling `.flowui` files under **Palette → Plugin controls**. Drop **Signal/Meter** onto a form to preview its controls without running the graph. In Preview, click **Read signal**. The shared **Level** node supplies a sample and the GUI-only **Meter Text** node formats the label as **75%**.

With tests and the FileSystem plugin enabled, building `FlowGUIFormTests` also builds the Signal example. For a Release build, set `FLOW_PLUGIN_PATH` to the absolute path of `<build>/FlowGUI/examples/SignalPlugin/plugins/Release`. Run `flow FlowGUI/examples/SignalPlugin/Level.flow` to clamp the input 120 and print 100. Open `Meter.flowui` from the same example folder in FlowStudio to edit the component's graph.

The host stores `plugin:Signal/Meter.flowui`. Deploy the module and its `.controls` folder together. The embedded form runs its own logic. The host can handle its control events or exchange messages. Plugin events pass values across runtimes without exposing control references. An existing plugin can supply forms without a companion library.

## Read a file with a FlowGraph plugin

Open `examples/FileDashboard.flowui` in Designer and click **Load Prices** in Preview, or open the same file in `flowgui`. The graph reads the included `prices.csv` with the FlowGraph FileSystem plugin. The **Form / Asset Path** node resolves the CSV path beside the form, so the example works from any working directory.

The build includes the [FileSystem and Graphics packages](../Docs/ExtensionManager.md#bundled-extensions) under `bin/plugins`. Designer, Preview, and `flowgui` also load compatible FlowGraph plugins from `FLOW_PLUGIN_PATH`. Keep the `plugins` directory beside the executable and use plugins built for the same FlowGraph ABI. The form records which plugins supply its logic nodes. `--check` and Preview report a missing required plugin before they run the form.

FlowGUI is licensed under GPL-3.0-only.
