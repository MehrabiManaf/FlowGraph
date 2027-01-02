# FlowGraph 0.9.0 review before publication

Local review based on FlowGraph `11209bc` and GLWidgets `d675794`. The results below describe local verification before the hosted release checks.

## Verification

| Check | Local evidence |
| --- | --- |
| Windows release with both editors, runners and bundled extensions | All 41 CTest entries passed. The Qt test checks the two ordinary Concat inputs and three advanced inputs. |
| GLWidgets on Windows | Both CTest entries passed, including transformed geometry entering a clipped Canvas. |
| CentOS 9 x64, GCC 11, Debug, AddressSanitizer and UndefinedBehaviorSanitizer | All three core-only CTest entries passed with leak detection, both with the bundled font and with system DejaVu Sans. No leak suppression was used. |
| Installed runtime | A separate CMake consumer found FlowGraph 0.9 and reported 40 for Tick(4) on both systems. |
| Extension SDK | Temperature ran from an extracted package with its private native library on both platforms and returned 68.0. The relocated Windows SDK also built Signal and checked its form and script. |
| Catalogs and documentation | Repeated CLI extraction produced identical JSON. Qt extraction produced no source translation changes. The node reference matched. Studio loads the 77 form-only entries for each language alongside Core. |
| Changed examples | Both files.flow and DiskAnalyser.flowui passed the corresponding runner's check. |

The macOS build previously rejected aggregate initializers in TextEdit history. The optional style endpoint now has a member initializer. A new macOS build is still required. CentOS core-only checks complement the Ubuntu full build, including the Qt and GL editors, and its optimized sanitizer build.

## Architecture and performance

Core holds the shared drawing command and transform value. Graphics owns the authoring nodes, codecs and CPU renderer. FlowGUI adapts the commands to GLWidgets. Neither the core contract nor the command record depends on a graphics API or a window.

Each drawing command stores its affine matrix. Keyed replacements compare both geometry and transform and retain paint order. The matrix adds six floats per command. Translation and positive uniform scaling use the existing Canvas transform path. The general path applies an inverse bound for culling and maps vertices while preserving the original scissor. Consecutive commands with equal transforms share this work. Path rendering reuses scratch storage and ellipse rendering reuses a unit circle. The general affine path is for flat primitives. Nested clip changes and 3D scenes are outside this API.

Graphics shares only the immutable bundled font face across text commands. Size and synthetic styling remain per command. The system and user-supplied font paths remain reloadable. HarfBuzz now releases process caches on supported platforms during unload.

On this Windows machine, a script recorded 2,500 identical labels, committed the drawing and wrote one PNG. The two Release builds differed only in reuse of the embedded face. Alternating the builds, discarding one warm-up per build and taking seven measurements each gave median end-to-end times of 308.8 ms without reuse and 138.3 ms with reuse. PNG bytes matched. This measures a repeated-label workload. It does not measure live Canvas FPS or general VM throughput. FlowGraphBench also completed three runs at scale 0.1.

## Node migration

| Existing graph | Recommended for new graphs |
| --- | --- |
| File Name, Parent Folder, Extension | Split Path provides Name, Folder and Extension. Stem is advanced. |
| Write Line | Write Text with the advanced New Line input enabled. Existing Write Text graphs keep their original byte output. |
| Draw Polyline, Draw Polygon | Draw Path with Closed and an optional Brush. Set the Pen and Brush explicitly when matching a legacy polygon. |

These older nodes remain executable and carry deprecation metadata. Recursive enumeration and copy or move overwrite options are advanced. Recursive deletion stays visible. Binary and text I/O, file and memory codecs, and opening and ending a drawing remain distinct because the data contracts, side effects or failure paths differ. See the [Graphics guide](../Plugins/Graphics/README.md) for transform order, composition and pivot behavior.

## Independent extensions

The shared Painter and drawing entry layout changed before the SDK freeze. The 0.9.0 SDK now reports ABI 7. Rebuild development plugins from ABI 5 or 6 and released 0.8.0 plugins from ABI 4. Keep optional providers in independent repositories and packages.

The current host supports runtime modules, GUI companion nodes, reusable form templates and private libraries. Extensions using these contracts can ship independently after 0.9.0. Image frames can travel through the shared CPU Image type. Media, Network and Database still need their own ABI 7 builds, dependency and license review, clean-machine tests and signed catalog entries. Arbitrary native widget integration, new VM contracts or shared GPU surfaces require a separate host API review. The SDK test covers a sample dependency and does not establish compatibility of a future FFmpeg distribution.

Before listing each package, validate the extracted archive and run its scripts and forms on each supported platform. Publish the exact checked archives, prepare a higher catalog sequence, sign offline and verify the downloads using the [catalog procedure](ExtensionCatalog.md). Keep the signing key out of the SDK and CI.

## Pull request review

- [FlowGraph #1](https://github.com/MehrabiManaf/FlowGraph/pull/1) addresses missing floating-point from_chars in older libc++. Request changes. Core/Source/BuiltinsString.cpp still instantiates parseNumber<double> using from_chars. The fallback rejects non-finite numbers while the native branch can accept them. Exercise both branches for overflow, underflow, locale, plus signs and non-finite values. Retain the localized digit handling in Try Parse Float.
- [FlowGraph #2](https://github.com/MehrabiManaf/FlowGraph/pull/2) is a suitable build fix. The generated manifest avoids a command line proportional to asset count. An isolated comparison of the two embedding methods produced byte-identical C++ with all 98 inputs. The release candidate includes the manifest change. A second test on Windows used an 18,775-character manifest under a long path containing spaces and reproduced the same C++ byte for byte.
- [GLWidgets #1](https://github.com/MehrabiManaf/GLWidgets/pull/1) supports an external event loop and device, useful for embedded hosts. Request changes. The patch conflicts in GlyphAtlas.cpp. The external-host-only condition also excludes Linux Fontconfig discovery. Changing the exported Scheduler::tick signature removes the old binary symbol. Preserve the no-argument overload or plan the ABI break. Separate teardown changes and test successful frame pumping, failed surface acquisition, device replacement, multi-window recovery and the default run loop. The proposed tests cover callback order and incomplete host rejection.

## Release gate

Review the two local diffs together. Commit GLWidgets first and pin the resulting revision in FlowGraph. After approval, validate the exact revisions through the protected branches' required checks. Verify the release artifacts, SDK and checksums before publishing a tag or starting the Media release work.
