// Copyright (c) 2026 Git Manager contributors. MIT License.
import {readFile, readdir, lstat} from 'node:fs/promises';
import {createHash} from 'node:crypto';
import {execFileSync} from 'node:child_process';
import {resolve, join} from 'node:path';
import {pathToFileURL} from 'node:url';

const hash = bytes => createHash('sha256').update(bytes).digest('hex');

function verifySourceArchive(path, source, cmake) {
  const directory = 'git-manager/';
  // Only list members or read specific files to stdout. Never materialize
  // archive-controlled paths or follow archive links in the workspace.
  const tar = (args, maxBuffer) => execFileSync('tar', args, {
    encoding: 'utf8', maxBuffer, stdio: ['ignore', 'pipe', 'pipe'],
  });
  let members;
  try {
    members = tar(['--quoting-style=escape', '-tzf', path], 32 * 1024 * 1024).trimEnd().split('\n');
  } catch {
    throw Error('Invalid source archive.');
  }
  const entries = new Set(members);
  if (entries.size !== members.length || members.some(name =>
    !name.startsWith(directory) || name.split('/').some(part => ['.', '..', '.git'].includes(part)) ||
    name.split('/')[1] === 'build'))
    throw Error('Unexpected path in the source archive.');
  const readMember = name => {
    if (!entries.has(directory + name)) throw Error(`Missing source archive member: ${name}.`);
    return tar(['-xOzf', path, '--', directory + name], 1024 * 1024);
  };
  if (readMember('CMakeLists.txt') !== cmake) throw Error('Source archive CMakeLists.txt differs from the checked-out project.');
  if (!entries.has(directory + 'src/app/Gittyup.cpp')) throw Error('Missing application source in the source archive.');
  const head = execFileSync('git', ['-C', source, 'rev-parse', 'HEAD'], {encoding: 'utf8'}).trim();
  const tree = execFileSync('git', ['-C', source, 'ls-tree', '-rz', head], {encoding: 'utf8', maxBuffer: 16 * 1024 * 1024});
  let manifest = `Git Manager ${head}\n`;
  for (const entry of tree.split('\0')) {
    if (!entry.startsWith('160000 commit ')) continue;
    const [metadata, module] = entry.split('\t');
    manifest += `${module} ${metadata.split(' ')[2]}\n`;
    if (!members.some(name => name.startsWith(directory + module + '/') && !name.endsWith('/')))
      throw Error(`Missing submodule source in the source archive: ${module}.`);
  }
  if (readMember('SOURCE-REVISION.txt') !== manifest) throw Error('Source revision manifest differs from the checked-out commit.');
  const sourceInputs = 'Scintilla 5.6.6\n' +
    'https://downloads.sourceforge.net/project/scintilla/scintilla/5.6.6/scintilla566.tgz\n' +
    'SHA-256 b6b08598c68fac90990d010c1142494d707530602b5320753274d045c2b02189\n';
  if (readMember('SOURCE-INPUTS.txt') !== sourceInputs) throw Error('Source inputs manifest differs from the pinned Scintilla release.');
  for (const name of ['include/Scintilla.h', 'License.txt']) {
    if (!entries.has(directory + 'dep/scintilla/scintilla/' + name)) throw Error(`Missing Scintilla source archive member: ${name}.`);
  }
}

export async function releaseFiles(directory, source = '.') {
  const names = (await readdir(directory)).sort();
  const version = (await readFile(join(directory, 'Version.txt'), 'utf8')).trim();
  if (!/^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)$/.test(version)) throw Error('Release version must be X.Y.Z.');
  const cmake = await readFile(join(source, 'CMakeLists.txt'), 'utf8');
  const projectVersion = ['MAJOR', 'MINOR', 'PATCH'].map(part => {
    const match = cmake.match(new RegExp(`set\\(GITTYUP_VERSION_${part}\\s+(\\d+)\\)`));
    if (!match) throw Error('Cannot read project version.');
    return match[1];
  }).join('.');
  if (version !== projectVersion) throw Error('Artifact version differs from the checked-out project.');
  const debNames = ['amd64', 'arm64'].map(arch => `git-manager_${version}_${arch}.deb`);
  const rpmNames = ['x86_64', 'aarch64'].map(arch => `git-manager-${version}-1.${arch}.rpm`);
  const appImageNames = ['x86_64', 'aarch64'].map(arch => `git-manager_${version}_${arch}.AppImage`);
  const dmgNames = ['arm64', 'x86_64'].map(arch => `git-manager_${version}_${arch}.dmg`);
  const sourceName = `git-manager_${version}_source.tar.gz`;
  const assetNames = [...debNames, ...rpmNames, ...appImageNames, ...dmgNames, sourceName];
  const expected = ['Version.txt', ...assetNames.flatMap(name => [name, `${name}.sha256`])].sort();
  if (JSON.stringify(names) !== JSON.stringify(expected)) throw Error('Expected exactly eight platform packages, one source archive, their SHA-256 files and Version.txt.');
  const files = [];
  for (const name of names) {
    const path = join(directory, name);
    if (!(await lstat(path)).isFile()) throw Error(`Asset must be a regular file: ${name}`);
    const bytes = await readFile(path);
    files.push({name, bytes, digest: `sha256:${hash(bytes)}`});
  }
  const bytesFor = name => files.find(file => file.name === name).bytes;
  for (const name of assetNames) {
    const checksum = bytesFor(`${name}.sha256`).toString('utf8');
    if (checksum !== `${hash(bytesFor(name))}  ${name}\n`) throw Error(`Asset SHA-256 does not match: ${name}.`);
  }
  verifySourceArchive(join(directory, sourceName), source, cmake);
  for (const name of debNames) {
    const fields = execFileSync('dpkg-deb', ['--field', join(directory, name), 'Package', 'Version', 'Architecture'], {encoding: 'utf8'});
    const metadata = Object.fromEntries(fields.trim().split('\n').map(line => line.split(/:\s+/, 2)));
    if (metadata.Package !== 'git-manager' || metadata.Version !== version ||
        !['amd64', 'arm64'].includes(metadata.Architecture) || name !== `git-manager_${version}_${metadata.Architecture}.deb`)
      throw Error(`Debian package metadata does not match the release: ${name}.`);
    execFileSync('dpkg', ['--validate-version', metadata.Version], {stdio: 'pipe'});
  }
  // The native package jobs verify the installed application, bundled Flow,
  // version and architecture. Recheck the transport format here so a renamed
  // file or an accidentally uploaded build log cannot satisfy the contract.
  for (const name of rpmNames) {
    if (!bytesFor(name).subarray(0, 4).equals(Buffer.from([0xed, 0xab, 0xee, 0xdb])))
      throw Error(`Invalid RPM package signature: ${name}.`);
  }
  for (const name of appImageNames) {
    const appImage = bytesFor(name);
    const machine = name.endsWith('_aarch64.AppImage') ? 183 : 62;
    if (appImage.length < 64 || !appImage.subarray(0, 6).equals(Buffer.from([0x7f, 0x45, 0x4c, 0x46, 2, 1])) ||
        !appImage.subarray(8, 11).equals(Buffer.from([0x41, 0x49, 2])) || appImage.readUInt16LE(18) !== machine)
      throw Error(`Expected a native Type 2 AppImage: ${name}.`);
  }
  for (const name of dmgNames) {
    const dmg = bytesFor(name);
    if (dmg.length < 512 || dmg.subarray(dmg.length - 512, dmg.length - 508).toString('ascii') !== 'koly')
      throw Error(`Invalid macOS disk image: ${name}.`);
  }
  return {version, files};
}

export async function publishRelease({repository, sha, version, files, token, runURL, fetcher = fetch}) {
  if (!/^[\w.-]+\/[\w.-]+$/.test(repository) || !/^[0-9a-f]{40}$/.test(sha) || !token) throw Error('Invalid release repository, commit or token.');
  const root = `https://api.github.com/repos/${repository}`;
  const tag = `v${version}`;
  async function request(path, {method = 'GET', body, binary = false, optional = false} = {}) {
    const response = await fetcher(path.startsWith('https://') ? path : root + path, {
      method,
      headers: {Authorization: `Bearer ${token}`, Accept: binary ? 'application/octet-stream' : 'application/vnd.github+json',
        'X-GitHub-Api-Version': '2022-11-28', ...(body ? {'Content-Type': Buffer.isBuffer(body) ? 'application/octet-stream' : 'application/json'} : {})},
      body: body ? Buffer.isBuffer(body) ? body : JSON.stringify(body) : undefined,
    });
    if (response.status === 404 && optional) return null;
    if (!response.ok) {
      const error = Error(`GitHub ${method} ${path}: HTTP ${response.status}: ${(await response.text()).slice(0, 1000)}`);
      error.status = response.status;
      throw error;
    }
    return binary ? Buffer.from(await response.arrayBuffer()) : response.json();
  }
  async function checkTag() {
    const ref = await request(`/git/ref/tags/${tag}`, {optional: true});
    if (!ref) return false;
    let object = ref.object;
    for (let depth = 0; object.type === 'tag' && depth < 8; ++depth) object = (await request(`/git/tags/${object.sha}`)).object;
    if (object.type !== 'commit' || object.sha !== sha) throw Error(`${tag} already points to another commit. Bump the project version; tags are never moved.`);
    return true;
  }
  async function findRelease() {
    const published = await request(`/releases/tags/${tag}`, {optional: true});
    if (published) return published;
    // Draft releases may be absent from the public tag endpoint.
    for (let page = 1; ; ++page) {
      const releases = await request(`/releases?per_page=100&page=${page}`);
      const match = releases.find(release => release.tag_name === tag);
      if (match) return match;
      if (releases.length < 100) return null;
    }
  }
  let tagged = await checkTag();
  let release = await findRelease();
  if (release && !tagged) throw Error('Release exists without its expected tag. Refusing to repair conflicting release state.');
  if (!tagged) {
    try { await request('/git/refs', {method: 'POST', body: {ref: `refs/tags/${tag}`, sha}}); }
    catch (error) { if (error.status !== 422) throw error; }
    tagged = await checkTag();
    if (!tagged) throw Error('Tag creation did not produce the reviewed commit.');
  }
  if (!release) {
    try {
      release = await request('/releases', {method: 'POST', body: {tag_name: tag, target_commitish: sha,
        name: `Git Manager ${version}`, draft: true, prerelease: false,
        body: `Verified packages from commit ${sha}: Ubuntu 24.04 (.deb), Fedora (.rpm), Linux (.AppImage), and macOS (.dmg, ad-hoc signed, not notarized), for x86_64 and ARM64.\n\nChecks and package verification: ${runURL}\n\nDownload the package for your platform and architecture and its SHA-256 file. Verify with sha256sum -c <package>.sha256 on Linux or shasum -a 256 -c <package>.sha256 on macOS.`}});
    } catch (error) {
      if (error.status !== 422) throw error;
      release = await findRelease();
      if (!release) throw error;
    }
  }
  if (release.tag_name !== tag || release.prerelease) throw Error('Conflicting release metadata.');
  const assets = [];
  for (let page = 1; ; ++page) {
    const batch = await request(`/releases/${release.id}/assets?per_page=100&page=${page}`);
    assets.push(...batch);
    if (batch.length < 100) break;
  }
  if (assets.some(asset => !files.some(file => file.name === asset.name))) throw Error('Release contains unexpected assets; refusing to modify it.');
  const missing = [];
  // Validate every existing asset before uploading anything to an interrupted
  // draft. A conflict in a later asset must not partly extend that draft.
  for (const file of files) {
    const matching = assets.filter(asset => asset.name === file.name);
    if (matching.length > 1) throw Error(`Duplicate release asset: ${file.name}`);
    const asset = matching[0];
    if (asset) {
      const digest = asset.digest || `sha256:${hash(await request(`/releases/assets/${asset.id}`, {binary: true}))}`;
      if (digest !== file.digest || asset.size !== file.bytes.length || asset.state !== 'uploaded') throw Error(`Existing release asset differs: ${file.name}. Assets are never overwritten.`);
    } else {
      if (!release.draft) throw Error(`Published release is missing ${file.name}. Refusing to change a published release.`);
      missing.push(file);
    }
  }
  for (const file of missing) {
    const url = new URL(release.upload_url.replace(/\{.*$/, ''));
    if (url.origin !== 'https://uploads.github.com' || url.pathname !== `/repos/${repository}/releases/${release.id}/assets`) throw Error('Unexpected release upload URL.');
    url.searchParams.set('name', file.name);
    const uploaded = await request(url.href, {method: 'POST', body: file.bytes});
    if (uploaded.state !== 'uploaded' || uploaded.size !== file.bytes.length || (uploaded.digest && uploaded.digest !== file.digest)) throw Error(`Uploaded asset validation failed: ${file.name}`);
    if (!uploaded.digest && `sha256:${hash(await request(`/releases/assets/${uploaded.id}`, {binary: true}))}` !== file.digest)
      throw Error(`Uploaded asset bytes differ: ${file.name}`);
  }
  if (!await checkTag()) throw Error('The reviewed tag disappeared before release publication.');
  if (release.draft) await request(`/releases/${release.id}`, {method: 'PATCH', body: {draft: false}});
  console.log(`Verified release ${tag} at ${sha}; existing tags and assets were retained.`);
}

if (process.argv[1] && import.meta.url === pathToFileURL(resolve(process.argv[1])).href) {
  try {
    if (process.env.GITHUB_ACTIONS !== 'true' || process.env.GITHUB_EVENT_NAME !== 'push' || process.env.GITHUB_REF !== 'refs/heads/main') throw Error('Publishing is restricted to a GitHub Actions main push.');
    const sha = execFileSync('git', ['rev-parse', 'HEAD'], {encoding: 'utf8'}).trim();
    if (sha !== process.env.GITHUB_SHA) throw Error('Checked-out commit differs from the successful workflow commit.');
    const {version, files} = await releaseFiles(process.argv[2] || 'release-artifact');
    await publishRelease({repository: process.env.GITHUB_REPOSITORY, sha, version, files, token: process.env.GITHUB_TOKEN,
      runURL: `${process.env.GITHUB_SERVER_URL}/${process.env.GITHUB_REPOSITORY}/actions/runs/${process.env.GITHUB_RUN_ID}`});
  } catch (error) { console.error(error.message); process.exitCode = 1; }
}
