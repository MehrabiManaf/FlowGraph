# FlowGraph extensions

This is the accepted design and rollout plan following FlowGraph 0.8.0. The milestones below distinguish the target design from what the released applications support today.

**Current implementation** covers the package format, [project dependencies](ExtensionProjects.md) and an [Extension Manager](ExtensionManager.md) with offline installation and support for signed downloads. FileSystem and Graphics ship as [bundled extensions](ExtensionManager.md#bundled-extensions). The [official catalog repository](https://github.com/MehrabiManaf/FlowGraph-Extensions) exists. The [launch guide](ExtensionCatalog.md#prepare-the-first-official-catalog-locally) covers local preparation, offline rehearsal and staging. Public distribution still needs the official key, a signed candidate, workflow configuration and a reviewed first release.

The separate [Extension SDK](ExtensionSDK.md) enables independent builds before Media, Network and Database ship. Temperature demonstrates a runtime-only provider. Signal adds a GUI companion and a reusable form control. The release workflow packages the SDK separately for Windows and Linux. Extension authors can adapt the included CI template for their repositories.

## Decisions

- Keep **FileSystem** and **Graphics** in the standard download. Distribute **Media**, **Network**, **Database** and future providers separately. A minimal script should start without initializing codecs, database clients or GUI code.
- An **extension** is what a user installs. A **plugin** is a native module that registers types and nodes. A package may include a runtime plugin, a GUI companion, form controls, private libraries, translations, examples, documentation and licenses.
- Publish independent versions and platform builds through GitHub Releases. Plan separate repositories for Media, Network and Database, plus an official catalog in FlowGraph-Extensions. Each provider tests against the supported FlowGraph SDKs in its own CI. The catalog lists compatible artifacts, sizes, checksums, publisher, license and release notes. Start with one official source.
- Install once per user. Activate and resolve dependencies per project. Keep multiple versions on disk, separated by ID, version, platform, architecture and ABI. Use `%LOCALAPPDATA%\FlowGraph\Extensions` on Windows and `$XDG_DATA_HOME/FlowGraph/extensions` on Linux (default `~/.local/share/FlowGraph/extensions`). Support a portable extensions directory beside the application. Embedded hosts decide which sources and plugins to allow.
- Keep the application version, native plugin ABI and extension version independent. A manifest preflight can reject a platform or version mismatch without loading native code. The loader must still validate the compiled ABI, including compiler family, standard library configuration and layout. Apply the published-node deprecation policy in [CONTRIBUTING.md](../CONTRIBUTING.md) to extensions too.

## Project experience

1. Discover manifests without loading libraries. A generated index of types, nodes and controls can later support search before activation.
2. Save direct requirements inside the single `.flow` or `.flowui` project file. Record stable IDs, allowed version ranges and the exact versions used. Prefer a compatible recorded version. Recompute inferred requirements from the entire application, including types, nested containers, function signatures, plugin controls and embedded forms. Preserve explicit requirements even without a node. Resolve indirect dependencies in dependency order. Diagnose conflicts, missing versions and cycles.
3. Load only selected modules. Both script and form projects can use the runtime module. Only GUI hosts activate the optional UI companion. Keep private libraries out of plugin discovery. Retain the existing native loader and explicit host loading APIs for legacy integrations. Never unload a module while its objects or callbacks are live. Defer replacement or removal until the project closes or the application restarts.
4. Offer **Install & Open**, **Open Anyway** and **Cancel** when a project needs an unavailable extension. Preserve unknown nodes, pins, links, controls and properties on round trips. Block execution until required dependencies are ready. Never install or execute native libraries from arbitrary URLs or paths supplied by a project.
5. Provide **Discover**, **Installed**, **Updates** and **Project** in the Studio Extension Manager. Show publisher, compatibility, capabilities, examples, size, license, dependencies and update history. Support offline installation, rollback and explicit confirmation for native code. Verify publisher or signed catalog data and artifact hashes before extracting into staging. Check archive paths, links, collisions and size limits before atomic installation.

## Boundaries

| Component | Responsibility |
| --- | --- |
| FlowGraphCore | Runtime, Registry, shared types and native plugin ABI |
| FlowGraphExtensions | Manifest, compatibility, discovery and dependency resolution without GUI or network libraries |
| FlowGraphExtensionManager | Catalog, verification, download, installation and updates |
| FlowStudio | User interaction and project integration |
| flow and flowgui | Run resolved projects offline without the online manager |

Keep Media processing usable from scripts and UI controls optional. Ship one Media extension initially and review the FFmpeg build and redistribution materials before release. Network should use the same script and GUI separation. Database should expose shared connection, query and result types with independently installable providers such as SQLite and PostgreSQL.

## Milestones

| Order | Deliverable | Completion check |
| --- | --- | --- |
| 1 | [Extension package format and manifest](ExtensionManifest.md), versioning and host compatibility | Validate packages and reject incompatible metadata without running plugins |
| 2 | [Shared project dependency management](ExtensionProjects.md) | Both formats preserve explicit and inferred requirements, resolve transitive versions and report conflicts |
| 3 | [Local installation and a simple Extension Manager](ExtensionManager.md) | Install an offline `.fgext`, inspect, activate, update and remove safely |
| 4 | Migrate FileSystem and Graphics | Both remain bundled and existing projects run |
| 5 | [Official catalog](ExtensionCatalog.md) and online installation | Discover and verify compatible releases, restore missing requirements with consent |
| 6 | Media | Independent package and CI, script processing and optional GUI features |
| 7 | Network | Independent package and CI, script and form examples |
| 8 | Database | Shared database API and independently selectable providers |
| 9 | Portable export and command line | Export only the required runner, modules, assets and licenses. Support headless list, search, install, update, remove and restore |

Use the same resolved dependency set for future native executable export and cross-compilation, choosing artifacts for the target platform.
