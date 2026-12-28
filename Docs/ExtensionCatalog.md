# Signed extension catalog

The first part of milestone 5 covers publishing metadata, verification, planning downloads and checking an archive before installation. It runs locally. FlowStudio still installs files offline. No catalog server, release key or automatic network request is enabled.

## Prepare a catalog

Build the developer tool and sample with `cmake --build build/windows-release --config Release --target fgext-catalog SignalPackage`. The tool is excluded from application installs. Use the appropriate build directory and platform suffix for your machine.

Place a recipe named `releases.json` alongside the archives. Use one entry per build and a new sequence number for each catalog. Set `expires` to a future Unix time in seconds. The repository and expiration below are for local tests only.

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

Run `fgext-catalog prepare releases.json catalog.json`. This reads each archive without loading its modules, adds its full manifest, compressed size in bytes and lowercase SHA-256 digest, and validates the resulting document. Keep the filename unique within the staging folder. The client constructs the artifact URL from the GitHub repository, tag and asset. Project files have no field for a server or a signing key.

## Verify a signature

Sign the exact bytes of `catalog.json` using Ed25519 in an isolated signing environment. The detached signature is 64 raw bytes. Preserve the original bytes across publishing, including line endings. Keep the private key out of the repository, packages, applications and build logs.

For a disposable test, run the following with Node.js 20 in the catalog folder. The private key exists only for this process. These test credentials have no authority in FlowStudio.

```js
const fs = require('node:fs')
const crypto = require('node:crypto')
const { publicKey, privateKey } = crypto.generateKeyPairSync('ed25519')
const bytes = fs.readFileSync('catalog.json')
fs.writeFileSync('catalog.sig', crypto.sign(null, bytes, privateKey))
fs.writeFileSync('test-key.bin', Buffer.from(publicKey.export({ format: 'jwk' }).x, 'base64url'))
```

Run `fgext-catalog verify catalog.json catalog.sig test-key.bin`. Verification uses [Monocypher](https://monocypher.org/download/) with a separately supplied 32-byte raw public key. This command proves a match against the key you supplied. Production clients must pin the trusted key independently of the downloaded data.

## Consumer behavior

- `Catalog::verify` checks the signature before JSON parsing. It rejects expired catalogs, sequences below the caller's last accepted sequence, unknown fields, duplicate builds or asset URLs, and attempts to replace bundled extensions. Limits are 4 MiB per catalog and 4096 releases.
- `Catalog::downloads` uses the project dependency resolver. Pass the installed and bundled packages as the local set. Recorded versions have priority, followed by local compatible builds and then compatible downloads. The returned indices identify only missing builds in dependency order. This operation does not activate code or write to the store.
- After user approval, `Catalog::installApproved` checks freshness, byte count, digest and manifest against the selected catalog entry. It reuses the offline installer's archive validation, staging directory and atomic publication per package.

The remaining Studio work includes pinning the production key, persisting the accepted sequence, fetching the catalog and archives over HTTPS, and showing the complete download plan for confirmation. The runners stay offline.
