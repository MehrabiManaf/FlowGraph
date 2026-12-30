# Signed extension catalog

[FlowStudio](ExtensionManager.md) reads the [official signed catalog](https://github.com/MehrabiManaf/FlowGraph-Extensions/releases/latest). [Sequence 1](https://github.com/MehrabiManaf/FlowGraph-Extensions/releases/tag/catalog-1) launched with no optional downloads. FileSystem and Graphics ship with the applications. Builds without a pinned key keep offline installation and do not attempt network access.

## Configure a distribution

The default build embeds the 32 raw public key bytes from `Extensions/Manager/catalog-key.bin`. The SHA-256 fingerprint of the launch key is `70d39289241d7ce99af9d91c0953e7dba6bb30ec96c0d2ba2f73500e3504d94e`. A distributor can explicitly supply `-DFG_CATALOG_PUBLIC_KEY=/absolute/path/to/trusted-key.bin` when configuring FlowStudio. A project cannot substitute another key or server. Only configure a key you independently trust for the official source.

Studio requests `catalog.sig` and `catalog.json` from the latest GitHub Release of `MehrabiManaf/FlowGraph-Extensions`. Publish both assets together after the package releases are available. Use a higher sequence for every content change, including expiry changes. Studio records the highest accepted sequence and digest per key in the extension store. An older catalog or different content under an accepted sequence is rejected. A refresh failure leaves installed versions unchanged.

Studio uses WinHTTP on Windows and libcurl 7.61 or newer on other platforms. On Ubuntu install `libcurl4-openssl-dev` when building Studio. The runners do not link the downloader.

## Rehearse the launch offline

In a full native build with tests enabled, run the catalog tests from the repository root. Adjust the build directory for your machine.

```sh
cmake --build build/windows-release --config Release
ctest --test-dir build/windows-release -C Release -R ExtensionCatalog --output-on-failure
```

The native rehearsal creates a temporary signing identity. Sequence 1 starts empty, sequence 2 adds the Signal archive and sequence 3 renews it. Both tools check each signature. The checker audits the archives and sequence history. With Git installed the test stages the first signed pair in a disposable local repository. The rehearsal contacts no remote services.

To build the two tools with Ninja, use the following configuration. No Qt, GLWidgets, plugin or editor checkout is needed. The initial build fetches the archive and signature libraries unless already cached.

```sh
cmake -S . -B build/catalog -G Ninja -DCMAKE_BUILD_TYPE=Release -DFG_BUILD_CATALOG_TOOL=ON -DFG_BUILD_GLEDITOR=OFF -DFG_BUILD_FLOWGUI=OFF -DFG_BUILD_EDITOR=OFF -DFG_BUILD_TESTS=OFF -DFG_BUILD_PLUGINS=OFF -DFG_BUILD_EXAMPLES=OFF -DFG_INSTALL=OFF -DFG_SHARED=OFF
cmake --build build/catalog --target fgext-catalog fgext-sign
```

## Prepare the first official catalog locally

These steps document the one-time launch. For subsequent releases, [prepare a catalog with packages](#prepare-a-catalog-with-packages) using the next sequence and reuse the original signing key.

The initial catalog lists zero downloads. FileSystem and Graphics ship with the application. Signal and Temperature are SDK examples. Add the first independent extension in a later sequence when its assets are ready.

Run the checker from the root of the FlowGraph checkout. This example uses an empty sibling checkout of [FlowGraph-Extensions](https://github.com/MehrabiManaf/FlowGraph-Extensions) on branch `main`. Choose a fresh working directory on the same filesystem. Adjust the checker path to match your build.

```sh
build/catalog/bin/fgext-catalog first-prepare build/catalog-sequence-1 ../FlowGraph-Extensions
```

The tool creates the workflow, README, Git attributes and ignore rules in the empty checkout. It writes the recipe and unsigned `catalog.json` outside that checkout. Omitting the last argument creates a standalone template under the working directory. Review the printed digest and expiry. The default lifetime is 90 days from preparation. If the launch is delayed, update the recipe and prepare fresh bytes before signing.

### Check the offline handoff

Keep the original `catalog.json` and its recorded SHA-256 on the review machine. After [signing offline](#sign-offline), copy only `catalog-key.bin` and `catalog.sig` into `build/catalog-sequence-1/`. Obtain the public key fingerprint independently from the offline terminal. Do not take the expected hashes from files on the transfer medium.

Run the following command from the FlowGraph checkout. Replace the two placeholders with the 64 hexadecimal digits of each SHA-256, public key first.

```sh
build/catalog/bin/fgext-catalog first-import build/catalog-sequence-1 PUBLIC_KEY_SHA256 CATALOG_SHA256
```

The checker compares both hashes, verifies the signature and expiry, requires sequence 1 and checks any referenced archives. Only then does it create `Extensions/Manager/catalog-key.bin`. It refuses to replace an existing key. This step makes the key available to subsequent builds. It does not commit, stage a candidate or contact GitHub.

Rebuild the checker and verify the signed catalog against the key compiled into the extension manager. Use the same CMake configuration as FlowStudio for this check. An explicit `FG_CATALOG_PUBLIC_KEY` overrides the default key. The verification runs locally without modifying the extension store.

```sh
cmake --build build/catalog --target fgext-catalog
build/catalog/bin/fgext-catalog verify build/catalog-sequence-1/catalog.json build/catalog-sequence-1/catalog.sig --embedded
```

### Stage a reviewed candidate

Review and commit the public key in FlowGraph. Then run the following command from that commit.

```sh
build/catalog/bin/fgext-catalog first-stage build/catalog-sequence-1 ../FlowGraph-Extensions
```

The tool checks the public key against the committed bytes and the workflow against the template. It verifies the signed pair and local packages again, then places only the two signed catalog files in a new `candidate/` directory. It prints the key fingerprint and the revision for `FLOWGRAPH_COMMIT`. Review all files before any public push.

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

## Sign offline

Use the [standalone signer](../Tools/ExtensionCatalog/SignTool.cpp) built for the offline machine. Its Windows Release build uses the static MSVC runtime. It does not load FlowGraphCore, GUI or network libraries. To prepare a ZIP containing the executable, notices, Persian instructions and the exact catalog, run the generated packaging script. On Linux omit the `.exe` suffix.

```sh
cmake "-DSIGNER=build/catalog/bin/fgext-sign.exe" "-DCATALOG=build/catalog-sequence-1/catalog.json" "-DOUTPUT=build/offline.zip" -P build/catalog/Extensions/Manager/PackageOffline.cmake
```

Compare the archive and JSON digests against the review machine through an independent channel. Inspect the sequence, expiration and package list before signing. Extract the ZIP and run the following commands in that directory.

On the first run, choose a new directory on private local storage outside any Git checkout and separate from the transfer medium. The example uses a relative path. The command asks twice for a hidden passphrase of at least 16 characters. Use a long, unique passphrase.

```sh
./fgext-sign keygen ../flowgraph-keys
```

Keep `catalog-private.fgkey` and an offline backup on private storage. Preserve the passphrase separately. Record the printed SHA-256 fingerprint of the raw public key. Reuse this key directory for later sequences. Generating another pair would change the key clients trust.

The native key file uses the FlowGraph `FGKEY001` format. It stores an encrypted Ed25519 seed using Monocypher's Argon2id (64 MiB, three passes, one lane) and XChaCha20-Poly1305. It cannot import the earlier prototype's PEM keys. Public keys and detached signatures retain the same raw formats.

For every release, supply the SHA-256 digest of the reviewed JSON as the last argument. The command reads the passphrase from the terminal. It checks the digest, catalog header, expiry and matching key pair, then verifies the detached signature before creating `catalog.sig` beside the input. Existing files are never overwritten.

```sh
./fgext-sign sign ../flowgraph-keys catalog.json <reviewed-sha256>
./fgext-sign verify catalog.json catalog.sig ../flowgraph-keys/catalog-key.bin
./fgext-sign fingerprint ../flowgraph-keys/catalog-key.bin
```

Return only `catalog-key.bin` (32 bytes, first release) and `catalog.sig` (64 bytes). Compare the public key fingerprint with the one recorded offline. Verify the signature against the original JSON on the review machine, then audit the complete candidate. Keep private files and passphrases off the transfer medium and out of the repositories.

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

Run `ExtensionCatalogTests --official-smoke` to fetch the latest signed catalog through the same client as FlowStudio and count Discover and Updates offers. It records the accepted sequence and digest. Set `FLOW_EXTENSION_HOME` to an absolute temporary directory to isolate the test from your normal store.
