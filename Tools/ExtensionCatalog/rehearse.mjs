// SPDX-License-Identifier: MIT
// Simulate two releases with an ephemeral key. No credentials or network required.
import { createHash, generateKeyPairSync, sign } from 'node:crypto'
import { execFileSync } from 'node:child_process'
import { constants, copyFileSync, createReadStream, mkdirSync, mkdtempSync, readFileSync, writeFileSync } from 'node:fs'
import { basename, join } from 'node:path'

const [tool, output, ...files] = process.argv.slice(2)
if (!files.length) {
  console.error('Usage: node rehearse.mjs <fgext-catalog> <output-directory> <archive.fgext> [...]')
  process.exit(2)
}
mkdirSync(output, { recursive: true })
const root = mkdtempSync(join(output, 'rehearsal-'))
const key = join(root, 'test-key.bin')
const { publicKey, privateKey } = generateKeyPairSync('ed25519')
writeFileSync(key, Buffer.from(publicKey.export({ format: 'jwk' }).x, 'base64url'))
const releases = []
for (const file of files) {
  const asset = basename(file)
  const target = join(root, asset)
  if (!asset.endsWith('.fgext')) throw new Error('Expected an extension archive')
  copyFileSync(file, target, constants.COPYFILE_EXCL)
  const hash = createHash('sha256')
  for await (const chunk of createReadStream(target)) hash.update(chunk)
  releases.push({ repository: 'Example/Rehearsal', tag: 'v1.0.0', asset, license: 'Test only', sha256: hash.digest('hex') })
}
const run = (...args) => execFileSync(tool, args, { stdio: 'inherit' })
let previous = '--first'
for (const sequence of [1, 2]) {
  const folder = join(root, 'catalog-' + sequence)
  mkdirSync(folder)
  const recipe = join(root, 'releases-' + sequence + '.json')
  const expires = Math.floor(Date.now() / 1000) + sequence * 86400
  writeFileSync(recipe, JSON.stringify({ schemaVersion: 1, sequence, expires, releases }, null, 2))
  const json = join(folder, 'catalog.json')
  const signature = join(folder, 'catalog.sig')
  run('prepare', recipe, json)
  writeFileSync(signature, sign(null, readFileSync(json), privateKey))
  run('verify', json, signature, key)
  run('audit', folder, key, previous, root)
  previous = folder
}
console.log('Local test catalogs and disposable public key in', root)
