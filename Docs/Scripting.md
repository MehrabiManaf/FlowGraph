# Writing scripts

How to edit, run and debug scripts in `flowstudio` and `flow`, and how the nodes behave. Every built-in node, with its pins and
defaults, is in [NodeReference.md](NodeReference.md).

## flowstudio keys

| | |
|-|-|
| Add a node | right-click the canvas or press Space, or drag from a pin and release on empty space (the list is filtered to nodes that fit) |
| Connect | drag between pins; Alt+click a pin breaks its links; double-click a data link to add a reroute |
| Variables | drag a variable from *My Script* onto the canvas (Ctrl = Get, Alt = Set, otherwise a menu) |
| Edit | Ctrl+Z / Ctrl+Y, Ctrl+C / X / V, Ctrl+D duplicate, Del delete, `C` add comment box (wraps the selection) |
| Navigate | wheel zooms, middle / right drag pans, Home frames everything, F frames the selection; *View > Snap to Grid* and *Grid Snap Size* |
| Refactor | *Edit > Collapse to Function* (or right-click a node) moves the selected nodes into a new function and calls it in their place: links that come in become inputs, links that go out become outputs. One undo step |
| Find | Ctrl+F finds nodes by title, comment or value in every graph; Shift+F12 (or right-click > *Find References*) lists the nodes that use the selected variable or function; double-click a result to go there |
| Run | F5 runs the launch configuration chosen in the toolbar and continues a paused script, F6 pauses it (the toolbar's Run button turns into Pause while the script runs); Shift+F5 stop |
| Debug | F9 toggles a breakpoint, F10 / F11 / Shift+F11 step over / into / out; hover pins while paused to see values; *Debug > Execution Speed* slows execution so the animated links are visible |
| View | Shift+Alt+Enter (*View > Full Screen*) switches full screen on and off; *View > Colors* (Dark, Light, Dusk, Sand, Turquoise, or as the system) and *View > Style*; *View > Language*. *File > Open Recent* lists the last 10 scripts |

## Launch configurations

What *Run* does in flowstudio is described by **launch configurations**, stored next to the script as `script.flowlaunch`
(*Debug > Launch Configurations...*, or the button next to the toolbar's list, edits them):

```json
{ "format": "flowlaunch", "version": 1, "selected": "Verbose",
  "configurations": [
    { "name": "Verbose", "args": ["-v", "input.txt"], "cwd": "work", "env": { "MODE": "debug" },
      "pluginPaths": ["plugins"], "stepDelayMs": 0 } ] }
```
`args` become `Args` of `Main`; `env` and `cwd` apply while the script runs (`cwd` and `pluginPaths` are relative to the
script's folder); `stepDelayMs` is the slow motion used while debugging. `flow --launch Verbose script.flow` uses the same file.

## Running scripts with flow

```
flow [options] script.flow [arguments...]
  --check          load and compile the script, but do not run it
  --plugins DIR    load the plugins in DIR as well (repeatable)
  --no-plugins     disable automatic plugin loading and project extensions
  --reference [F]  write the Markdown reference of every node, event, class and enum (plugins included) and exit
  --launch NAME    use configuration NAME of script.flowlaunch (arguments, environment, working directory, plugins)
```

* Plugins are loaded from the directories in the **`FLOW_PLUGIN_PATH`** environment variable (separated like `PATH`) and
  from the `plugins` folder next to the program. Its FileSystem and Graphics packages are available by default. See [bundled extensions](ExtensionManager.md#bundled-extensions).
* The script is checked before it is run: a script that needs an event or a plugin `flow` does not provide is refused.
* Exit code: the code given to the **Exit** node, `0` when the script ends normally, `1` when it fails at run time,
  `2` when it cannot be loaded or has compile errors. Ctrl+C aborts the script.

## Optional pins and extra inputs

Click **Advanced** at the bottom of a node to see optional inputs and outputs.
Connected pins and explicitly edited values stay visible when you collapse it.
Right-click an unconnected input and choose **Reset to Default** to clear the override.
Opening the section is local to the view. Editing a value changes the script and supports Undo.

For graphics values, **Break Point**, **Break Size**, **Break Rect**, **Break Pen**
and **Break Color** expose the components together. Expand **Break Color** for Alpha.
**Get Image Info** shows Width and Height, with Pixel Format, Alpha Mode and Pixel
Byte Count under **Advanced**. Older individual getters still execute.

Use **+ Add Input** on **Concat** (String or Bytes), **Add**, **Multiply**, **Min**, **Max**,
**And**, **Or** and **Xor**. Inputs run from A through Z in order. To reduce the count,
use **Inputs** in Details. Disconnect or reset the trailing inputs first.
On String Concat, set **Separator** to a space and turn on **Skip Empty** to join optional
parts of a name without stray spaces.

Some search results insert the same operation with different settings. For example, searching
for **Print Warning** creates **Print String** with **Level** set to **Warning**.
Existing graphs keep the old operations for the deprecation period.

| Old node | Replacement | Setting |
| --- | --- | --- |
| Print Warning / Print Error | Print String | Level = Warning / Error |
| Trim Start / Trim End | Trim | Side = Start / End |
| Find Last | Find | Direction = Backward |
| Pad Right | Pad | Side = Right |

All matching pins retain their names. **Pad Left** now appears as **Pad** with the left side
selected by default. **Set Entry** is the new name of Map **Add** and retains its original ID.

## How the nodes behave

* **Events** belong to the application: a script handles them (`Main` in `flow` and `flowstudio`), it cannot add its own.
  Functions, variables and their types are the script's own. Function parameters can be passed by value, by reference or as
  const (checked when the script is compiled).
* **For Loop** visits `First <= Index < Last` by default. A negative **Step** counts down.
  **Include Last** includes the endpoint when the step lands on it. A zero step raises an error.
  For example, First = 6, Last = 0, Step = −2 with Include Last visits 6, 4, 2 and 0.
* **Flow nodes:** Branch, Sequence, For Loop, For Each, For Each Entry (maps, in key order), While, Break, Delay, Select,
  Switch on Int / String / any enum, Do Once, Gate (Enter / Open / Close / Toggle) and Flip Flop. Do Once, Gate and Flip Flop
  remember their state for as long as the script runs. For Each and For Each Entry have a *Descending* input: last element
  (greatest key) first. On arrays and **For Each Character**, **Start** skips that many items
  in traversal order, **Count** limits the number visited, and **Index** retains the original position.
  **Flip Flop** can be reset to A. **Sequence** can run its outputs in reverse order.
* **Delay** waits at the node: the next node runs when the time is up. A loop through a Delay (repeat every second) or a Branch
  (a way out) is fine; the editor refuses a link that would make a value depend on itself, or an execution loop with no way out.
* **Generic nodes** (`T` in Add / Select / For Each / array and map nodes) take their type from what is connected to them.
* **Print String** supports Info, Warning and Error. The Output Log colors the messages.
  `flow` writes warnings and errors to stderr. Errors printed this way do not stop the script.
  **Category** adds a bracketed prefix and **Enabled** controls whether a message is written.
* **Set Entry** adds or updates a map entry. **Add Only** rejects existing keys and **Update Only**
  rejects absent keys. **Success** reports whether a write took place and **Inserted** reports a new key.
* **Array Add** with **Unique** returns the existing index on a duplicate and leaves **Added** false.
  **Set Item** with **Resize If Needed** fills intervening elements with their type defaults.
  **Slice** selects a range using Start and Length, then traverses it with Step. A negative step starts
  at the end of that range. **Remove At** requires the entire requested range to be valid.
* **Find** searches from Start through the end of the text, even when looking for the last match.
  **Allow Overlap** on **Find All** or **Count Occurrences** lets `aa` match twice in `aaa`.
  **Split** limits the number of separators consumed with **Max Splits**. It trims items before
  removing empty items when both options are enabled.
* **Strings** are UTF-8 and there is no char type: a character is a string of length 1, in every language. Length, Substring,
  Find and Character At count characters, not bytes (`Length("سلام")` is 4); Byte Length gives the size in bytes. For Each
  Character goes through a text once: faster than Character At in a loop. **Format** (`"{Name} is {Age}"`) gets an input per
  placeholder in *Details > Inputs*; `{{` and `}}` are literal braces.
* **Bytes** are data, not text: the content of a file, a BLOB, a network message. A `bytes` value is one shared buffer, cheap to
  pass along whatever its size; a `byte` is a number from 0 to 255 that works where an int does (a value out of range wraps around:
  300 becomes 44). *From Text* / *To Text* convert between text and bytes (UTF-8; *To Text* says in *Valid* whether the bytes were
  UTF-8), *To Base64* / *From Base64* and *To Hex* / *From Hex* write and read them as text, *To Array* / *Make Bytes* turn them
  into an `array<byte>` and back for the array nodes. Print String shows a preview (`bytes(5): 48 65 6C 6C 6F`); a bytes default
  is typed as hex.
* **Structs** are record types a script declares (*My Script > Structs*, then the fields in *Details*: name, type, default,
  description). *Make Point* builds one from its fields, *Break Point* gives its fields, *Set Point.X* changes one field in place.
  A struct is a value, like an array: setting a variable or passing it to a function by value makes a copy, while Set Field
  changes the struct it is connected to (a variable, an element of an array...). Fields can be of any type, other structs too;
  a struct holds itself only through an array or a map (`Children: array<Tree>`). Variables, function parameters and containers
  can be of a struct type; the application's events and functions cannot (they do not know the script's structs). Renaming a
  struct or a field updates every type and node that uses it, and *Find References* lists them; a running script that is
  changed keeps its values field by field.
* **Time:** a timestamp is seconds since 1970-01-01 00:00 UTC, as a float. *Now* and *Seconds Since Start* read the clock once
  per run. *Break Date Time* / *Make Date Time* convert to and from year, month, day... in local time or UTC (out of range values
  carry over: month 13 is January); *Format Date Time* writes `%Y-%m-%d %H:%M:%S` style text, *Parse Date Time* reads ISO 8601
  (`2026-10-18T14:30:05.250+02:00`).
* **Random Int / Random Float** draw one number per run that every connected pin reads; *Set Random Seed* makes a run repeatable.
* **An enum literal** (*Weekday.Friday* in the palette) shows its value in its title; *Details > Value* chooses another one.
* **System nodes** (in `flow` and `flowstudio`, and in applications that add them): *Run Command* runs a program to its end
  (Exit Code, Output, Error Output, an optional Timeout); *For Each Output Line* runs one and its loop body for each line as it
  comes (Break ends the program); *Operating System* says Windows / Linux / macOS / Other. *Use Shell* runs a command line with
  cmd.exe or /bin/sh. The script waits, the application does not; Stop, a Break or the end of the script kill the program and
  everything it started.

## The FileSystem plugin

It comes with `flow` and `flowstudio` (category *File System*):

* **File:** Open File (Read, Write or Append) gives a `File` to read a line at a time (Read Line, Read Text, Is At End) or to
  write a piece at a time (Write Line, Write Text); each write is in the file at once. Close it when it is done. Files that are
  not text (images, archives, binary formats) are read with Read Bytes (Count bytes, or all the rest) and written with Write
  Bytes, as `bytes`; a text read at the start of a file skips its UTF-8 byte order mark, a bytes read does not.
* **Files and Folders:** Copy, Move, Delete, Create Folder, List Folder, For Each File (patterns like `*.txt;*.md`, Recursive).
* **Paths** and **Information** (pure): Join Path, Parent Folder, File Name, Extension, Change Extension, Absolute Path,
  Current / Temp / Home Folder; Exists, Is File, Is Folder, File Size, Last Modified.

The nodes that work on the disk go on with **Then**, or with **Failed** and the reason in **Error** when it cannot be done (a
missing file, writing a file opened for Read, a closed file, a full disk): that is not a script error. Big work (a copy, a big
read or write) runs in the background: the script waits, the application does not, and Stop stops the work. A file that is too
big to read at once goes to Failed; read it a line at a time with Read Line. Paths are UTF-8, relative to the working directory
(the `cwd` of a launch configuration); files are read and written as UTF-8 text.
