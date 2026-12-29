# Signed extension catalog

Milestone 5 includes publishing metadata, verification, download planning and HTTPS installation in [FlowStudio](ExtensionManager.md). The public catalog and production signing key have not been published. Builds without a pinned key keep offline installation and do not attempt network access.

## Configure a distribution

The default build uses `Extensions/Manager/catalog-key.bin` when present. The official key has yet to be provisioned. A distributor can explicitly supply `-DFG_CATALOG_PUBLIC_KEY=/absolute/path/to/trusted-key.bin` when configuring FlowStudio. The build embeds the 32 raw public key bytes. A project cannot substitute another key or server. Only configure a key you independently trust for the official source.

Studio requests `catalog.sig` and `catalog.json` from the latest GitHub Release of `MehrabiManaf/FlowGraph-Extensions`. Publish both assets together after the package releases are available. Use a higher sequence for every content change, including expiry changes. Studio records the highest accepted sequence and digest per key in the extension store. An older catalog or different content under an accepted sequence is rejected. A refresh failure leaves installed versions unchanged.

Studio uses WinHTTP on Windows and libcurl 7.61 or newer on other platforms. On Ubuntu install `libcurl4-openssl-dev` when building Studio. The runners do not link the downloader.

## Rehearse the launch offline

Build the developer tool and a sample package in a full native build. From the repository root, run the following commands with Node.js 20 or newer. Adjust the build directory and platform suffix for your machine.

```sh
cmake --build build/windows-release --config Release --target fgext-catalog SignalPackage
node Tools/ExtensionCatalog/rehearse.mjs build/windows-release/bin/fgext-catalog.exe build/catalog-test build/windows-release/FlowGUI/examples/SignalPlugin/package/Release/Signal-1.0.0-windows-x64.fgext
```

The script accepts additional archives as separate arguments. It generates a disposable Ed25519 key in memory and exercises three releases. Sequence 1 starts empty, sequence 2 adds the supplied archives and sequence 3 renews them. Each release passes through the publisher's verification tool. The first also tests the repository template and local staging. The output folder contains the copied archives, recipes, signed catalogs and a test public key. The private key is discarded when the process exits. The test repositories are placeholders. Keep the test key out of production builds.

To build just the checker with Ninja, use the following configuration. No Qt, GLWidgets, plugin or editor checkout is needed. The initial build fetches the archive and signature libraries unless already cached.

```sh
cmake -S . -B build/catalog -G Ninja -DCMAKE_BUILD_TYPE=Release -DFG_BUILD_CATALOG_TOOL=ON -DFG_BUILD_GLEDITOR=OFF -DFG_BUILD_FLOWGUI=OFF -DFG_BUILD_EDITOR=OFF -DFG_BUILD_TESTS=OFF -DFG_BUILD_PLUGINS=OFF -DFG_BUILD_EXAMPLES=OFF -DFG_INSTALL=OFF -DFG_SHARED=OFF
cmake --build build/catalog --target fgext-catalog
```

## Prepare the first official catalog locally

The initial catalog lists zero downloads. FileSystem and Graphics ship with the application. Signal and Temperature are SDK examples. Add the first independent extension in a later sequence when its assets are ready.

From the FlowGraph checkout, use Node.js 20 or newer and a built checker. This example uses an empty sibling checkout of [FlowGraph-Extensions](https://github.com/MehrabiManaf/FlowGraph-Extensions) on branch `main`. Choose a fresh working directory on the same filesystem. Adjust the checker path to match your build.

```sh
node Tools/ExtensionCatalog/first.mjs prepare build/windows-release/bin/fgext-catalog.exe build/catalog-sequence-1 ../FlowGraph-Extensions
```

The tool creates the workflow, README, Git attributes and ignore rules in the empty checkout. It writes the recipe and unsigned `catalog.json` outside that checkout. Omitting the last argument creates a standalone template under the working directory. Review the printed digest and expiry. The default lifetime is 90 days from preparation. If the launch is delayed, update the recipe and prepare fresh bytes before signing.

Follow the signing instructions below. Place the detached signature at `build/catalog-sequence-1/catalog.sig` beside the exact reviewed JSON. From a reviewed FlowGraph commit containing the official public key, run the second command using the same paths.

```sh
node Tools/ExtensionCatalog/first.mjs stage build/windows-release/bin/fgext-catalog.exe build/catalog-sequence-1 ../FlowGraph-Extensions
```

The tool checks the public key against the committed bytes and the workflow against the template. It audits a copy of the signed pair with `--first`, then moves only those two files into a new `candidate/` directory. It prints the key fingerprint and the revision for `FLOWGRAPH_COMMIT`. Both commands operate locally without committing or publishing. Review all files before any public push.

## Prepare a catalog with packages

Place a recipe named `releases.json` alongside the archives. Include each build that should remain available for project restore. Start at sequence 1 and increase it for every revision. Set `expires` to a future Unix time in seconds. The repository and expiration below are for local tests only.

```json
{
  "schemaVersion": 1,
  "sequence": 1,
  "expires": 4102444800,
  "releases": [
    {
      "repository": "Example/Signal",
      "tag": "v1.0.0",
      "asset": "Signal-1.0.0-windows-x64.fgext",
      "license": "MIT",
      "notes": "Signal processing nodes and a meter control."
    }
  ]
}
```

Run `fgext-catalog prepare releases.json catalog.json`. This reads each archive without loading its modules, adds its full manifest, compressed size in bytes and lowercase SHA-256 digest, and validates the resulting document. To bind an entry to a reviewed artifact, include its lowercase `sha256` in the recipe. A mismatch stops preparation. Keep the filename unique within the staging folder. The client constructs the artifact URL from the GitHub repository, tag and asset.

## Verify a signature

Sign the exact bytes of `catalog.json` using Ed25519 in an isolated signing environment. The detached signature is 64 raw bytes. Preserve the original bytes across publishing, including line endings. Keep the private key out of the repository, packages, applications and build logs.

Run `fgext-catalog verify catalog.json catalog.sig trusted-key.bin`. Verification uses [Monocypher](https://monocypher.org/download/) with the same public key that will ship in Studio. This check covers signed metadata. The release audit also checks the archives.

## Audit a candidate

Put the signed pair in `candidate/`. For renewals, put the most recent public pair in `previous/`. Use the command that matches your situation.

```sh
# First release, using local archives
fgext-catalog audit candidate trusted-key.bin --first packages
# Renewal, using local archives
fgext-catalog audit candidate trusted-key.bin previous packages
# Renewal, fetching the actual public release assets one at a time
fgext-catalog audit candidate trusted-key.bin previous --online
```

The audit verifies the signatures before using the asset URLs. An expired previous catalog is valid for historical comparison only. The new sequence must increase. A build identified by ID, version, platform, architecture and ABI must retain its digest across consecutive catalogs. Replacing an asset at the same URL also fails. Publish corrected packages under new versions and URLs. The checker compares archive sizes, hashes and manifests, validates paths and decompresses payloads for CRC checks without installing or executing the plugins. Test native module loading separately on every target platform.

## Prepare the official repository

1. Generate and safeguard the production signing key outside GitHub. Independently verify its public key before committing only the 32-byte public part as `Extensions/Manager/catalog-key.bin` in FlowGraph. Build Studio and the checker from that reviewed revision.
2. The first-catalog tool provisions `.github/workflows/catalog.yml` from `Tools/ExtensionCatalog/Publish.yml` and sets up Git attributes. Set the repository variable `FLOWGRAPH_COMMIT` to the full 40-character FlowGraph commit ID containing the trusted key and checker. Ensure GitHub can fetch that revision. For manual setup, copy the workflow and keep the two candidate files byte-exact with these entries in the catalog repository's `.gitattributes`.

   ```text
   candidate/catalog.json binary
   candidate/catalog.sig binary
   ```

3. Publish the reviewed extension archives first. Commit the separately signed pair under `candidate/` in the catalog repository. Run **Check signed catalog** on its default branch. The read-only job checks the previous public release and downloads the packages from the signed URLs.
4. To prepare a draft, run the same workflow with **Create a draft release** enabled. A separate job with write permission checks the audited file digests and creates a draft named `catalog-<sequence>`. The signing key stays offline.
5. Review both assets before publishing the draft as the latest stable release. If another release went live in the meantime, audit against it again. Schedule a renewal before expiry. For a correction publish a higher sequence, preserving the historical artifacts of unaffected builds.

## Consumer behavior

- `Catalog::verify` checks the signature before JSON parsing. It rejects expired catalogs, sequences below the caller's last accepted sequence, unknown fields, duplicate builds or asset URLs, and attempts to replace bundled extensions. Limits are 4 MiB per catalog and 4096 releases.
- `Catalog::downloads` uses the project dependency resolver. Pass the installed and bundled packages as the local set. Recorded versions have priority, followed by local compatible builds and then compatible downloads. The returned indices identify only missing builds in dependency order. This operation does not activate code or write to the store.
- After user approval, `Catalog::installApproved` checks freshness, byte count, digest and manifest against the selected catalog entry. It reuses the offline installer's archive validation, staging directory and atomic publication per package.

The automated tests inject a local transport and exercise valid and invalid signed downloads without contacting GitHub. To check the HTTPS transport separately, run `ExtensionCatalogTests --https-smoke`. This reads the public GitHub homepage and does not install packages.
