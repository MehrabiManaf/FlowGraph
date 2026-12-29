# Future work on strings, dynamic controls and text

These proposals are deferred while [extension delivery](Extensions.md) takes priority. Names below are working names. The goal is to keep the common case simple in Designer and give Logic the same control over appearance and behavior at runtime.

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

## Strings

- Add reverse search, all matches, occurrence count, left and right slices, insertion, removal, prefix and suffix removal, split once, split lines, repeat, reverse, one-sided trim and blank checks. Offer advanced options for case sensitivity and replacement limits.
- Add strict Try Parse Int, Float and Bool with separate success and value outputs. Distinguish valid zero, malformed input, trailing characters and overflow. Include character classification, comparison, number formatting, padding and code point conversion.
- Document code point, grapheme and byte offsets. Preserve existing indexing semantics and follow the [published-node policy](../CONTRIBUTING.md) for incompatible changes. Test Unicode casing, whitespace, combining marks, Persian and emoji.

## Dynamic controls and views

Build on FlowGUI's typed targets and GLWidgets' existing list, tree and table delegates. Keep logical control state in the model, keyed by stable item identity and column where applicable. The view owns and recycles the visible widgets. Dispatch UI changes through the form and check the binding before delivering queued events.

Support both direct construction in Logic and reusable Designer templates. Start with a download list containing an image, title, progress bar and pause/remove buttons. Bind a typed record to each item. Prefer direct property bindings for ordinary fields and expose an item-bound event for custom behavior. Verify off-screen updates, scrolling, sorting, filtering, item removal, focus and editing with large models.

## Text in FlowGUI

- Provide a shared text style in Details and Logic for text-bearing controls, including labels, inputs, buttons, view items and chart text where applicable. Allow theme inheritance, reusable styles, local overrides and a reset to inherited values.
- Cover font family and fallback, size, weight, italic, underline, strikeout, foreground and background color including alpha, letter and line spacing, horizontal and vertical alignment, direction, wrapping and overflow. Define font resources and fallback behavior so a form can be deployed on another machine.
- Support styled runs within a line and different heights between lines. Keep plain strings usable everywhere. Provide append styled text, get/set selection, apply style to a range or selection, clear formatting and scroll to end. Specify copy/paste, undo/redo and style persistence across edits.
- Extend GLWidgets text layout and painting together. Keep caret navigation, selection and hit testing consistent for mixed Persian and Latin text, combining characters and different baselines. Preserve the efficient plain-text path and visible-line layout for large logs.
