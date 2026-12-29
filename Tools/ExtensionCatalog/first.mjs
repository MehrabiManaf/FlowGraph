// SPDX-License-Identifier: MIT
// Prepare a local catalog repository. This tool never signs, pushes or contacts GitHub.
import { createHash } from 'node:crypto'
import { execFileSync } from 'node:child_process'
import { copyFileSync, existsSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, renameSync, writeFileSync } from 'node:fs'
import { isAbsolute, join, relative, resolve, sep } from 'node:path'
import { fileURLToPath } from 'node:url'

const workflow = new URL('./Publish.yml', import.meta.url)
const repoName = 'FlowGraph-Extensions'
const sha256 = bytes => createHash('sha256').update(bytes).digest('hex')

export function prepareFirst(tool, directory, checkout) {
  const root = resolve(directory)
  const repo = checkout ? resolve(checkout) : join(root, repoName)
  if (checkout && (!existsSync(join(repo, '.git')) || readdirSync(repo).some(file => file !== '.git')))
    throw new Error('Choose an empty catalog checkout.')
  const inside = relative(repo, root)
  if (checkout && !isAbsolute(inside) && inside.split(sep)[0] !== '..')
    throw new Error('Keep signing inputs outside the catalog repository.')
  mkdirSync(root) // Require a fresh directory. Never overwrite a pending signature.
  const recipe = join(root, 'releases.json')
  const expires = Math.floor(Date.now() / 1000) + 90 * 86400
  writeFileSync(recipe, JSON.stringify({ schemaVersion: 1, sequence: 1, expires, releases: [] }, null, 2) + '\n')
  const json = join(root, 'catalog.json')
  execFileSync(tool, ['prepare', recipe, json], { stdio: 'inherit' })
  mkdirSync(join(repo, '.github', 'workflows'), { recursive: true })
  copyFileSync(workflow, join(repo, '.github', 'workflows', 'catalog.yml'))
  writeFileSync(join(repo, '.gitattributes'), 'candidate/catalog.json binary\ncandidate/catalog.sig binary\n')
  writeFileSync(join(repo, '.gitignore'), '*\n!/.github/\n!/.github/workflows/\n!/.github/workflows/catalog.yml\n' +
    '!/.gitattributes\n!/.gitignore\n!/README.md\n!/candidate/\n!/candidate/catalog.json\n!/candidate/catalog.sig\n')
  writeFileSync(join(repo, 'README.md'), `# FlowGraph extension catalog

FlowStudio reads the signed catalog from the latest stable release of this repository.
The files in \`candidate/\` are for review. Extension packages are hosted by their publishers.
FileSystem and Graphics come with FlowGraph.

See the [catalog guide](https://github.com/MehrabiManaf/FlowGraph/blob/master/Docs/ExtensionCatalog.md)
for the review and release process. Keep signing keys offline.
`)
  console.log('Catalog repository:', repo)
  console.log('Unsigned first catalog:', json)
  console.log('Expires:', new Date(expires * 1000).toISOString())
  console.log('SHA-256:', sha256(readFileSync(json)))
}

export function stageFirst(tool, directory, publicKey, checkout) {
  const root = resolve(directory)
  const repo = checkout ? resolve(checkout) : join(root, repoName)
  const candidate = join(repo, 'candidate')
  if (existsSync(candidate)) throw new Error('Candidate already staged.')
  if (!readFileSync(workflow).equals(readFileSync(join(repo, '.github', 'workflows', 'catalog.yml'))))
    throw new Error('Publication workflow changed. Review the template before staging.')
  // Verify the exact copies that will be moved into the repository together.
  const scratch = mkdtempSync(join(root, 'audit-'))
  const pair = join(scratch, 'candidate')
  mkdirSync(pair)
  for (const file of ['catalog.json', 'catalog.sig']) copyFileSync(join(root, file), join(pair, file))
  const key = join(scratch, 'catalog-key.bin')
  writeFileSync(key, publicKey)
  execFileSync(tool, ['audit', pair, key, '--first', root], { stdio: 'inherit' })
  renameSync(pair, candidate)
  console.log('Staged locally:', candidate)
  console.log('Public key SHA-256:', sha256(publicKey))
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const [action, tool, directory, checkout, ...extra] = process.argv.slice(2)
  try {
    if (!directory || extra.length || !['prepare', 'stage'].includes(action))
      throw new Error('Usage: node first.mjs <prepare|stage> <fgext-catalog> <working-directory> [catalog-checkout]')
    if (action === 'prepare') {
      prepareFirst(tool, directory, checkout)
    } else {
      const cwd = fileURLToPath(new URL('../../', import.meta.url))
      const git = (...args) => execFileSync('git', args, { cwd })
      const revision = git('rev-parse', 'HEAD').toString().trim()
      const keyPath = 'Extensions/Manager/catalog-key.bin'
      if (!existsSync(join(cwd, keyPath))) throw new Error('The official public key has not been provisioned.')
      const key = git('show', revision + ':' + keyPath)
      if (!key.equals(readFileSync(join(cwd, keyPath)))) throw new Error('Public key differs from the committed key.')
      stageFirst(tool, directory, key, checkout)
      console.log('FLOWGRAPH_COMMIT:', revision)
    }
  } catch (error) {
    console.error(error.message)
    process.exitCode = 1
  }
}
