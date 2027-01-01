# Strings, dynamic controls and text

## Available in 0.9.0

### Finding nodes and showing optional pins

Press **Space** over the graph to browse categories. Type `String.Replace` to narrow the results by category, `FindAll` to search without spaces, or `ATB` for **Append Text Block** in a form. Press **Enter** to insert the first match. Clear the search to return to the folders you had open.

On **Replace**, open **Advanced** to set **Ignore Case** or **Limit**. Connected pins and explicit input values remain visible when you collapse the section. Expanding a node only changes the current view.

### Text processing in Flow Script and FlowGUI

The [node reference](NodeReference.md) lists the String pins. Positions start at zero and count Unicode code points. A single emoji such as 😀 occupies one position and four UTF-8 bytes. An e followed by a combining acute accent occupies two positions even if the screen shows one glyph. **Reverse** also works by code point. Use **Byte Length** for an encoded byte count. A grapheme cluster can contain several code points.

- **Try Parse Int**, **Try Parse Float** and **Try Parse Bool** return both Value and Success. They trim Unicode whitespace and require a complete, in-range input. Check Success to distinguish invalid input from zero or false. Numbers accept Unicode decimal digits, including Persian and Arabic digits. Floats accept a decimal point or ٫ and scientific notation. Grouping separators, infinities and NaN are rejected. Bool accepts 1, 0, true and false with ASCII case variants.
- **Ignore Case** uses locale-independent Unicode case folding. Searching for SS in Straße returns index 4. A single S cannot match half of ß. Matches retain their positions in the original text. The comparison does not normalize combining sequences or apply language-specific sort rules.
- **Find All**, **Count Occurrences**, **Split** and **Replace** process non-overlapping matches from the left. An empty search pattern produces no edits and no counted matches. A negative replacement Limit means unlimited replacements. Zero leaves the input unchanged. **Split Lines** treats CRLF as one break and preserves empty lines, including the final one.
- **Format Int** accepts bases 2 through 36. **Format Float** uses fixed decimal places. Padding takes one code point and counts the width in code points.

To put each part of **String → Concat** on a separate line, expand **Advanced** and enable **New Line**. This uses LF in place of **Separator**. **Skip Empty** still applies. To conditionally start a new line in a Text Edit, leave A empty, connect the text to B and connect a Boolean to **New Line**. See **WriteBlock** below.

#### Comparing documents

[Text File Compare](../FlowGUI/examples/TextFileCompare.flowui) in **Examples > Advanced** uses **While Loop**, **Is At End** and **Read Line** to read two UTF-8 files. **Contains** selects lines before **Add** stores them in string arrays. Leave the filter empty to keep all lines. You can replace that condition in the **ReadTextFile** graph, or extract only part of each line before adding it. The form's single-string limit applies to individual lines and generated text blocks. Memory and rendering costs depend on how much text passes the filter.

The example enables **Advanced → Validate Text** on **Read Line** before filtering. An embedded NUL or malformed UTF-8 sends the read to **Failed**, closes the file and reports the error in the status bar. The previous comparison stays visible. **Read Text** has the same option. Both default to off for compatibility. Use **Read Bytes** for binary files.

**Diff Lines** accepts two string arrays in Flow Script or FlowGUI. Each item represents one line. The loop emits matching and changed rows in order. **Left Index** and **Right Index** are zero-based, with -1 for a gap. A real empty string has a valid index. **Changes** counts changed rows. **Ignore Case** and **Trim Lines** affect matching only. Very large edits can use a non-minimal alignment to bound memory.

In Advanced, enable **Inline** to split a replacement into matching and changed blocks. **First Block** marks the beginning of each aligned row. **Row Changed** applies to the whole row and **Changed** to the current block. The example uses these flags in **WriteBlock** to choose a background and append each block to a Text Edit. To link views, assign the same **Vertical scroll group** within a form. Use equal line heights and disable wrapping for row alignment.

#### Compatibility with 0.8.0

Saved graphs using `fn:String.To Upper`, `fn:String.To Lower` or `fn:String.Trim` retain their original behavior and receive a deprecation warning. For Unicode behavior, replace the node with the identically titled entry from the palette and reconnect String and Result. Their new IDs are `fn:String.Uppercase`, `fn:String.Lowercase` and `fn:String.Trim Whitespace`. Existing Parse Int and Parse Float still accept numeric prefixes. Existing search nodes default to case-sensitive matching.

### Controlling text updates

Open **Advanced → Batch Size** on **Append Text Block** to group consecutive writes within a form. Each block keeps its text and style. The setting counts blocks across editors, so two panes can update together. The UI can paint several batches in one frame.

- **1** (default) queues each block immediately.
- **128** queues each group of 128 blocks together. **Text File Compare** uses this setting in **WriteBlock**.
- **0** holds consecutive blocks until the current event ends. This keeps more text in memory and works best for bounded output.

Reading the text, issuing another UI command, changing the batch size or switching forms sends any pending blocks first. Styles that require font loading (a font file, bold or italic) also flush the batch so the node can report loading errors.

Use **Graphics → Color → Make Color HSV** to build a foreground or background color for **Make Text Style**. Hue is in degrees and wraps around the color wheel. Saturation and Value are percentages. For example, 120, 100, 100 gives green. **Advanced → Alpha** ranges from 0 to 255 and defaults to opaque.

### Building a row in Logic

Open [Reading List](../FlowGUI/examples/ReadingList.flowui) in FlowStudio and run it. Add two books with different progress values. Click **Log book** on each row, then **Clear list**. The rows disappear while the log remains. The example uses the book title as the button key.

1. In Designer, place a Vertical Layout called Rows inside the form. A named horizontal or vertical stack can also live inside a scroll area.
2. From Rows, call **Add Horizontal Layout**. Keep its Result if you want to remove just that row later.
3. Connect the row to the Target of **Add Label**, **Add Progress Bar** and **Add Button** in execution order. Each Result has the same control type as its Designer counterpart. Connect the progress bar to **Set Value** and give the button a Key such as `download-7`.
4. Handle **Rows → Button Clicked**. Its Key identifies the button even when nested inside a runtime layout. Use distinct keys for independent actions.
5. Call **Remove Control** on the saved row to remove its entire subtree. **Clear Dynamic Children** keeps all Designer children. **Is Valid** tests a previously created reference after removal or form close. Access through an expired reference reports a script error.

Use **Add Line Edit** or **Add Check Box** for editable rows. Connect **Text Changed**, **Submitted** or **Toggled** on the original layout. Each event supplies the child key with the new text or checked state.

Runtime children belong to the live form instance. Closing the form discards them. The host must be a named stack. Grids and dock containers cannot host these dynamic children. A List View has its own item model, described below.

### Forms in lists, trees and tables

Open [Download Queue](../FlowGUI/examples/DownloadQueue.flowui) in FlowStudio. The **Transfer card** form defines the layout and logic of each simulated download. Edit the card in Designer to change all three rows. No network connection is required.

1. Create another form in the same project. Give its root layout the desired margins and its controls suitable size policies.
2. On **Add Item** (List View), **Add Node** (Tree View) or **Set Cell** (Table View), expand **Advanced** and select the form from **Form**. Leave the selection on **Text** for a plain item.
3. Handle the child form's **Opened** event. **Get Item Context** gives you the original **Text**, the list or tree **Key**, or the zero-based model **Row** and column key **Column** of a table cell. Each card uses its own controls and shares the project's variables and debugger.
4. Use **Send to Parent** from a child event to report a string. Lists and trees receive **Item Message** with Key and Message. Tables receive **Cell Message** with Row, Column and Message.
5. A visible card can be released and rebuilt after scrolling, filtering or sorting. Save persistent data with **Set Item State** and read **State** from **Get Item Context** on each **Opened** event. The state starts as an empty string. Keep more complex records in application variables indexed by a stable item identifier. Widget references are valid only while that card is mounted.

**Set Item Field** stores a named string, integer, float or Boolean in the current item. Connect the same type to **Get Item Field**. If the name is absent or the type differs, the node returns **Default** and sets **Found** to false. These fields survive recycling and never share mutable widgets across rows.

User edits to Line Edit, Text Edit, Check Box, Spin Box, Slider and Combo Box survive remounting automatically. Password and hidden entry fields are excluded. The form restores values before **Opened**, so unconditional assignments in that event can overwrite them.

Replacing the item or cell starts a fresh instance. **Set Items**, **Set Rows** and **Clear** discard existing card state. Removing a tree branch also removes the state for its descendants. Form cells handle interaction through their own controls. Plain table cells continue to support inline editing.

### Reuse a text style

1. Set the font and text color on a control. To distribute the font with the form, use **Embed font in form**.
2. Choose **Text style → Save as style…** and enter a unique name. Select that style on controls in any form in the project.
3. Edit the font or text color on one control to override that part. **Reset overrides** restores both from the shared style. **Update shared style** publishes the local appearance to all linked controls. **Detach style** preserves its current appearance without further updates. Alignment and overflow stay local.
4. In Logic use **Set Text Style** on a control or connect **Get Text Style** to a text block or range. Supply the style name. An empty name follows the theme. Applied ranges keep a snapshot of the style.

### Editing text in Logic

In Designer, select a text-bearing control and open **Details → Appearance → Font**. The same picker used by **Make Text Style** previews the size, bold, italic, underline, strikeout, font file and face. Confirm once to apply the entire font. The reset button restores the theme font and preserves **Text color**. A size of zero inherits the theme. In Logic, connect the control to **Set Font**, **Set Font Size** or **Set Text Color**. Changing just the size preserves the other font settings. These also work on controls returned by **Add Button** and similar operations. A button's accent controls the surface separately from its text. Use **Draw Text** on a Canvas for positioned captions.

The **Status Bar** uses the same font and text color for its idle text and **Show Message**. Resetting the size restores the status bar's compact default of 12.

Label supports font size, text alignment, wrapping, ellipsis and color. A font size of zero follows the theme. Wrapping takes priority over ellipsis.

Line Edit, search mode and Text Edit share **Set Selection**, **Select All**, **Get Selected Text**, **Get Selection Start**, **Get Selection Length** and **Replace Selection**. Use the same indices as **Substring**. A newline counts as one position. A negative Length selects to the end. A zero Length moves the caret.

Text Edit offers **Append Line** with an optional **Tone** under **Advanced** (Normal, Muted, Success, Warning or Error), **Set Line Numbers** and **Scroll To End**. Older graphs using **Append Styled Line** still work.

### Mixing styles on one line

Open [Inline Text](../FlowGUI/examples/InlineText.flowui) and resize the window. The colored blocks share one logical line even when they wrap onto several rows. Select some words, click **Highlight selection**, then try **Clear formatting** and Undo.

The **Status** prefix is authored in Designer. Select the Text Edit and open **Details → Appearance → Initial text → Format text…**. Select a range or leave it unselected to format everything. Use **Font**, **Text color** and **Background** to change individual attributes. **Clear formatting** restores the control defaults for that range. **Apply** commits the draft as one Designer edit. **Cancel** leaves the form unchanged.

The form keeps the initial plain string in `text`. Optional `textStyles` entries use sorted, non-overlapping ranges with a zero-based `start` and a `length` in Unicode code points. A newline counts once. Explicit colors include alpha. Unstyled text inherits the control font, including an embedded face. Apply a project style from the formatting dialog to copy its embedded font into a range. A filename entered directly stays external.

1. Enable **Wrap text** in Details or call **Set Wrap Text** in Logic. The default is off so existing logs keep horizontal scrolling.
2. Use **Make Text Style** for each distinct appearance. Foreground and Background accept Color values including alpha. Leave them disconnected for inherited text and a transparent background. Connect a **Make Font** result, click the **T** beside the Font pin, or enter a literal such as `18, Bold, Italic, Underline`. Size is in device-independent pixels, with zero following the control. **Break Font** and **Split Pin** expose individual properties.
3. Pass the style to **Append Text Block**. Each call continues the last line. Include a newline in Text when you want a new logical line. Leaving Style disconnected appends plain text.
4. Use **Set Selection Style** to format existing text. With **Start** at its default of -1, the node uses the current selection. Leaving Style disconnected clears explicit formatting. Undo and Redo include formatting changes.

To mark a search result while preserving the user's caret and selection, open **Advanced** on **Set Selection Style**. Check that **Find** returned a nonnegative index, connect that index to **Start** and set **Length** to the search string's character count. A negative Length extends to the end of the document. Zero Length and ranges starting past the end leave the document unchanged. The indices count Unicode code points, including one for each newline. Soft wrapping does not change them.

To distribute a control's font with a form, use the folder button **Embed font in form** beside **Details → Appearance → Font**. Choose a TTF, OTF, TTC or OTC file up to 32 MiB that you have permission to share. For a collection, choose the zero-based **Face** in the font dialog. The form stores the filename and font bytes. Controls and forms in one project share a single copy of each file. Resetting the last control that uses it removes the resource on the next save.

Typing a path directly into **Font file** keeps an external reference. That file must be available on the target machine. Changing the filename in the dialog replaces an embedded font with an external reference. Fonts passed explicitly from Logic through **Make Font** also use external paths. No font file is required for the sample.

**Caret Changed** reports zero-based Line and Column. Column counts Unicode code points in the logical line. Soft wraps and layout changes leave both values intact. **Get Text** returns plain text. An explicit **Set Text** replaces the document and clears its formatting.

Copy or cut any part of a styled paragraph and paste it into another **Text Edit** in the same running application. Inline colors, background opacity, font, size, underline and strikeout follow the selected text across line breaks. Unstyled gaps use the destination's defaults. Undo restores the replaced text and formatting together. The system clipboard carries plain text for other applications. A new copy replaces the previous formatting even if the text is identical.

### Text placement

Label, Button, Line Edit, Search and Text Edit support text alignment and reading direction in Details and Logic. The default keeps existing forms intact. Labels and single-line fields use the UI direction for Start and End. Buttons center their captions. Text Edit uses left-to-right paragraphs for code and logs.

Choose **Auto** to follow the first strong character of each paragraph or force a direction for ambiguous content such as numbers. **Start** and **End** follow that direction. **Left**, **Center** and **Right** are independent of it. Soft wrapping keeps the paragraph direction. Reading direction leaves the control layout, line number gutter and scrollbars in place.

Set **Vertical text alignment** in Advanced, or expand **Set Text Alignment** in Logic and choose **Top**, **Center** or **Bottom**. **Keep** leaves the current vertical setting unchanged. A document taller than its viewport scrolls from the top. Text placement does not change the stored text, style ranges or caret indices.

**Line spacing** scales the natural height of each visual line in Label, Button and Text Edit. The initial text editor, Designer and runtime use the same multiplier. **Set Line Spacing** changes it in Logic without editing the text, changing the selection or recording an undo step. The default is 1 and the supported range in forms is 0.8–4.

**Text overflow** gives Label and Button a choice of Clip, Ellipsis or Wrap. With Wrap, **Max lines** limits the number of visible lines. The default of zero follows the available height. A shortened caption keeps its full text for hover and for later resizing. **Set Text Overflow** replaces the two separate Label operations in new graphs.

**Letter spacing** adjusts horizontal spacing in Label, Button, Line Edit, Search and Text Edit. **Set Letter Spacing** uses the same units as Details. The default of 0 keeps the font's normal shaping. Spacing respects combining marks and keeps Persian letters joined.

## Development order

| Step | Scope | Completion check |
| --- | --- | --- |
| 1 | FlowGraph Core string processing | Scripts can validate input, search, transform and format multilingual text with predictable indexing and error handling. |
| 2 | FlowGUI control identity and lifetime | A reference survives scrolling and rebinding. Removing its item or closing its form invalidates it safely. |
| 3 | Dynamic controls in Logic | Create a control or a layout, set properties, attach children, handle events and remove the subtree. |
| 4 | Widgets in ListView, TreeView and TableView | Rows and cells support interactive controls while the number of live widgets scales with the visible area. |
| 5 | Reusable form templates | Design a row or cell as an embedded form and bind its fields and events to an item. |
| 6 | GLWidgets styled text and layout | A line can mix fonts, sizes and colors, with correct shaping, selection, hit testing and scrolling. |
| 7 | Full typography and rich text in FlowGUI | Designer, preview and running forms agree. Logic can style an entire control, a selection or a range. |
| 8 | Optional Text Processing extension | Evaluate regex matching, search, captures, replacement and splitting as a separately installable package. |

## Later releases

- Exchange rich text with external editors. Formatted clipboard data currently stays within the application.
- Build arbitrary controls directly inside List View, Tree View and Table View. Use project forms as row and cell templates in 0.9.0.
