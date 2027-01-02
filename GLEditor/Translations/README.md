# Translations of FlowGraph Studio

`<code>.json` contains the texts of FlowStudio, the Project Browser, the FlowGUI Designer, and GLWidgets in one language.
The editor embeds these GLWidgets-format catalogs alongside the built-in node catalogs (`Core/Translations/<code>.json`). It
shows the language chosen in View > Language (System: the operating system's) at once. Only the texts change: the layout
stays left to right in every language.

Form-only node labels live in `FormNodes/<code>.json` using the Core node catalog format.
Studio merges these entries with the Core catalog at load time. Keep these files separate because
`flow --no-plugins --translations` can only regenerate nodes present in a script runtime.

To extract source changes, copy the catalog to a scratch file and run the extractor on the copy:

    python ThirdParty/GLWidgets/Tools/UpdateCatalog.py --language <code> --catalog <scratch-catalog.json> \
           Apps/Studio GLEditor/Source FlowGUI/src ThirdParty/GLWidgets/Library/Source ThirdParty/GLWidgets/Library/Include

Merge new and changed texts into the tracked catalog. Keep entries for labels resolved at runtime, such as designer properties,
layout choices, and menu shortcuts. The extractor only recognizes literal translation calls.

Most texts came from the Qt editor's translations (`Editor/Translations/flowgraph_<code>.ts`). Persian (`fa`) is reviewed
by the author; the other languages are machine translations, to be reviewed by native speakers.
