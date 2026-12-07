// Copyright (c) 2026 Git Manager contributors. MIT License.
import test from 'node:test';
import assert from 'node:assert/strict';
import {mkdtemp, mkdir, writeFile, readFile, rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {execFileSync, spawnSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {releaseFiles, publishRelease} from './publish-release.mjs';

const sha = 'a'.repeat(40), repository = 'fixture/git-manager', version = '0.9.0';
const digest = bytes => `sha256:${createHash('sha256').update(bytes).digest('hex')}`;
const platforms = ['git-manager_0.9.0_amd64.deb', 'git-manager-0.9.0-1.x86_64.rpm',
  'git-manager_0.9.0_x86_64.AppImage', 'git-manager_0.9.0_arm64.dmg', 'git-manager_0.9.0_x86_64.dmg',
  'git-manager_0.9.0_arm64.deb', 'git-manager-0.9.0-1.aarch64.rpm', 'git-manager_0.9.0_aarch64.AppImage'];
const sourceName = `git-manager_${version}_source.tar.gz`;
const files = [...[...platforms, sourceName].flatMap(name => [name, `${name}.sha256`]), 'Version.txt']
  .map(name => { const bytes = Buffer.from(`fixture ${name}`); return {name, bytes, digest: digest(bytes)}; });

function server({tag = null, draft, existing = [], annotated = false, failUpload = false, race = false, legacyDigest = false} = {}) {
  const state = {tag, release: draft === undefined ? null : {id: 7, tag_name: 'v0.9.0', draft, prerelease: false,
    upload_url: 'https://uploads.github.com/repos/fixture/git-manager/releases/7/assets{?name,label}'},
  assets: existing.map((file, i) => ({id: i + 1, name: file.name, size: file.bytes.length,
    digest: legacyDigest ? null : file.digest, state: 'uploaded', bytes: file.bytes})), writes: [], failed: false};
  const response = (value, status = 200) => new Response(JSON.stringify(value), {status, headers: {'content-type': 'application/json'}});
  state.fetcher = async (url, options) => {
    assert.equal(options.headers.Authorization, 'Bearer fixture-token');
    const parsed = new URL(url), path = parsed.pathname.replace('/repos/fixture/git-manager', '');
    const method = options.method, body = options.body && !Buffer.isBuffer(options.body) ? JSON.parse(options.body) : options.body;
    if (method !== 'GET') state.writes.push({path, method, body});
    if (path === '/git/ref/tags/v0.9.0') return state.tag ? response({object: {type: annotated ? 'tag' : 'commit', sha: annotated ? 'b'.repeat(40) : state.tag}}) : response({}, 404);
    if (path.startsWith('/git/tags/')) return response({object: {type: 'commit', sha: state.tag}});
    if (path === '/git/refs' && method === 'POST') { state.tag = body.sha; return response({}, race ? 422 : 201); }
    if (path === '/releases/tags/v0.9.0') return state.release && !state.release.draft ? response(state.release) : response({}, 404);
    if (path === '/releases' && method === 'GET') return response(state.release ? [state.release] : []);
    if (path === '/releases' && method === 'POST') {
      assert.equal(body.target_commitish, sha); assert.equal(body.draft, true);
      state.release = {id: 7, tag_name: body.tag_name, draft: true, prerelease: false,
        upload_url: 'https://uploads.github.com/repos/fixture/git-manager/releases/7/assets{?name,label}'};
      return response(state.release, 201);
    }
    if (path === '/releases/7/assets' && method === 'GET') return response(state.assets);
    if (parsed.origin === 'https://uploads.github.com' && method === 'POST') {
      if (failUpload && !state.failed) { state.failed = true; return response({message: 'fixture upload failure'}, 500); }
      const asset = {id: state.assets.length + 1, name: parsed.searchParams.get('name'), size: body.length, state: 'uploaded', digest: legacyDigest ? null : digest(body), bytes: body};
      state.assets.push(asset); return response(asset, 201);
    }
    if (path.startsWith('/releases/assets/')) {
      const asset = state.assets.find(asset => asset.id === Number(path.split('/').at(-1)));
      return new Response(asset.bytes);
    }
    if (path === '/releases/7' && method === 'PATCH') { assert.equal(body.draft, false); state.release.draft = false; return response(state.release); }
    throw Error(`Unexpected API call ${method} ${url}`);
  };
  return state;
}
const publish = state => publishRelease({repository, sha, version, files, token: 'fixture-token', runURL: 'https://github.com/fixture/git-manager/actions/runs/1', fetcher: state.fetcher});

test('new release uploads all exact bytes before publication; rerun makes no writes', async () => {
  const state = server(); await publish(state);
  assert.equal(state.tag, sha); assert.equal(state.release.draft, false); assert.equal(state.assets.length, files.length);
  for (const file of files) assert.deepEqual(state.assets.find(asset => asset.name === file.name).bytes, file.bytes);
  const count = state.writes.length; await publish(state); assert.equal(state.writes.length, count);
  assert.equal(state.writes.at(-1).method, 'PATCH');
});
test('interrupted draft is retryable and already uploaded assets are retained', async () => {
  const state = server({failUpload: true}); await assert.rejects(publish(state), /HTTP 500/);
  assert.equal(state.release.draft, true); assert.equal(state.tag, sha);
  await publish(state); assert.equal(state.release.draft, false); assert.equal(state.assets.length, files.length);
});
test('resume draft with one asset and verify legacy asset bytes without digest', async () => {
  const state = server({tag: sha, draft: true, existing: [files[0]], legacyDigest: true});
  await publish(state); assert.equal(state.assets.length, files.length);
  assert.equal(state.writes.filter(write => write.path === '/releases/7/assets').length, files.length - 1);
});
test('conflicting version/tag refuses every mutation', async () => {
  const state = server({tag: 'c'.repeat(40)}); await assert.rejects(publish(state), /another commit/); assert.equal(state.writes.length, 0);
});
test('different existing asset and incomplete published release are never overwritten', async () => {
  const wrong = {...files[0], digest: `sha256:${'0'.repeat(64)}`};
  for (const existing of [[wrong], [files[0]]]) {
    const state = server({tag: sha, draft: false, existing});
    await assert.rejects(publish(state), /differs|missing/); assert.equal(state.writes.length, 0);
  }
});
test('unexpected draft asset is refused without deletion or upload', async () => {
  const state = server({tag: sha, draft: true, existing: [{...files[0], name: 'unexpected.txt'}]});
  await assert.rejects(publish(state), /unexpected assets/); assert.equal(state.writes.length, 0);
});
test('draft conflict in a later asset refuses before uploading a missing earlier asset', async () => {
  // Use the same deterministic name ordering as releaseFiles: Version.txt first.
  const ordered = [...files].sort((a, b) => a.name < b.name ? -1 : a.name > b.name ? 1 : 0);
  assert.equal(ordered[0].name, 'Version.txt');
  const packageFile = ordered.find(file => file.name.endsWith('.deb'));
  const state = server({tag: sha, draft: true, existing: [{...packageFile, digest: `sha256:${'0'.repeat(64)}`}]});
  await assert.rejects(publishRelease({repository, sha, version, files: ordered, token: 'fixture-token',
    runURL: 'https://github.com/fixture/git-manager/actions/runs/1', fetcher: state.fetcher}), /Existing release asset differs/);
  assert.equal(state.writes.length, 0);
  assert.equal(state.assets.length, 1); assert.equal(state.release.draft, true);
});
test('annotated matching tag is accepted and concurrent tag creation is rechecked', async () => {
  await publish(server({tag: sha, annotated: true}));
  const state = server({race: true}); await publish(state); assert.equal(state.tag, sha);
});
test('actual Debian metadata and eight-package transport contract reject missing, renamed and corrupt artifacts', async () => {
  const dir = await mkdtemp(join(tmpdir(), 'git-manager-release-'));
  try {
    const packageRoot = join(dir, 'package'); await mkdir(join(packageRoot, 'DEBIAN'), {recursive: true});
    await writeFile(join(packageRoot, 'DEBIAN/control'), 'Package: git-manager\nVersion: 0.9.0\nArchitecture: amd64\nMaintainer: Fixture <fixture@example.invalid>\nDescription: Release fixture\n');
    const artifact = join(dir, 'artifact'); await mkdir(artifact);
    async function writeAsset(name, bytes) {
      await writeFile(join(artifact, name), bytes);
      await writeFile(join(artifact, `${name}.sha256`), `${digest(bytes).slice(7)}  ${name}\n`);
    }
    // Transport fixtures only: native package-bearing jobs perform the actual
    // RPM installation, AppImage extraction and macOS mount/start checks.
    const rpm = Buffer.from([0xed, 0xab, 0xee, 0xdb]);
    const image = Buffer.alloc(64);
    Buffer.from([0x7f, 0x45, 0x4c, 0x46, 2, 1]).copy(image);
    Buffer.from([0x41, 0x49, 2]).copy(image, 8); image.writeUInt16LE(62, 18);
    const dmg = Buffer.alloc(512); dmg.write('koly');
    const armImage = Buffer.from(image); armImage.writeUInt16LE(183, 18);
    await writeAsset(platforms[1], rpm);
    await writeAsset(platforms[2], image);
    await writeAsset(platforms[3], dmg);
    await writeAsset(platforms[4], dmg);
    await writeAsset(platforms[6], rpm);
    await writeAsset(platforms[7], armImage);
    async function buildDeb(name, arch, pkgVersion = '0.9.0') {
      await writeFile(join(packageRoot, 'DEBIAN/control'), `Package: git-manager\nVersion: ${pkgVersion}\nArchitecture: ${arch}\nMaintainer: Fixture <fixture@example.invalid>\nDescription: Release fixture\n`);
      execFileSync('dpkg-deb', ['--build', packageRoot, join(artifact, name)], {stdio: 'ignore'});
      await writeAsset(name, await readFile(join(artifact, name)));
    }
    await buildDeb(platforms[0], 'amd64');
    await buildDeb(platforms[5], 'arm64');
    await writeFile(join(artifact, 'Version.txt'), '0.9.0');
    const cmake = 'set(GITTYUP_VERSION_MAJOR 0)\nset(GITTYUP_VERSION_MINOR 9)\nset(GITTYUP_VERSION_PATCH 0)\n';
    await writeFile(join(dir, 'CMakeLists.txt'), cmake);
    const git = (...args) => execFileSync('git', ['-C', dir, ...args], {encoding: 'utf8'}).trim();
    git('init', '--quiet');
    git('add', 'CMakeLists.txt');
    const module = 'dep/example', moduleOid = 'b'.repeat(40);
    git('update-index', '--add', '--cacheinfo', `160000,${moduleOid},${module}`);
    git('-c', 'user.name=Fixture', '-c', 'user.email=test@example.invalid', '-c', 'commit.gpgSign=false', 'commit', '--quiet', '-m', 'Release fixture');
    const revision = `Git Manager ${git('rev-parse', 'HEAD')}\n${module} ${moduleOid}\n`;
    const kit = join(dir, 'git-manager');
    await mkdir(join(kit, module), {recursive: true});
    await mkdir(join(kit, 'src/app'), {recursive: true});
    await writeFile(join(kit, 'src/app/Gittyup.cpp'), 'int main() {}\n');
    await writeFile(join(kit, 'CMakeLists.txt'), cmake);
    async function packSource() {
      await writeAsset(sourceName, execFileSync('tar', ['-czf', '-', '-C', dir, 'git-manager']));
    }
    await assert.rejects(releaseFiles(artifact, dir), /one source archive/);
    await writeAsset(sourceName, Buffer.from('corrupt archive with a matching checksum'));
    await assert.rejects(releaseFiles(artifact, dir), /Invalid source archive/);
    await packSource();
    await assert.rejects(releaseFiles(artifact, dir), /Missing submodule source/);
    await writeFile(join(kit, module, 'example.c'), 'int example;\n');
    await packSource();
    await assert.rejects(releaseFiles(artifact, dir), /Missing source archive member: SOURCE-REVISION/);
    await writeFile(join(kit, 'SOURCE-REVISION.txt'), revision.replace(moduleOid, 'c'.repeat(40)));
    await packSource();
    await assert.rejects(releaseFiles(artifact, dir), /revision manifest differs/);
    await writeFile(join(kit, 'SOURCE-REVISION.txt'), revision);
    await packSource();
    await assert.rejects(releaseFiles(artifact, dir), /Missing source archive member: SOURCE-INPUTS/);
    const inputs = 'Scintilla 5.6.6\nhttps://downloads.sourceforge.net/project/scintilla/scintilla/5.6.6/scintilla566.tgz\n' +
      'SHA-256 b6b08598c68fac90990d010c1142494d707530602b5320753274d045c2b02189\n';
    await writeFile(join(kit, 'SOURCE-INPUTS.txt'), inputs.replace('b6b08598', '00000000'));
    await packSource();
    await assert.rejects(releaseFiles(artifact, dir), /inputs manifest differs/);
    await writeFile(join(kit, 'SOURCE-INPUTS.txt'), inputs);
    const scintilla = join(kit, 'dep/scintilla/scintilla');
    await mkdir(join(scintilla, 'include'), {recursive: true});
    await packSource();
    await assert.rejects(releaseFiles(artifact, dir), /Missing Scintilla source archive member: include\/Scintilla/);
    await writeFile(join(scintilla, 'include/Scintilla.h'), 'int scintilla();\n');
    await packSource();
    await assert.rejects(releaseFiles(artifact, dir), /Missing Scintilla source archive member: License/);
    await writeFile(join(scintilla, 'License.txt'), 'Fixture license\n');
    await mkdir(join(kit, '.git'));
    await packSource();
    await assert.rejects(releaseFiles(artifact, dir), /Unexpected path/);
    await rm(join(kit, '.git'), {recursive: true});
    await packSource();
    await writeFile(join(artifact, `${sourceName}.sha256`), `${'0'.repeat(64)}  ${sourceName}\n`);
    await assert.rejects(releaseFiles(artifact, dir), /SHA-256/);
    await packSource();
    assert.equal((await releaseFiles(artifact, dir)).files.length, files.length);
    await rm(join(artifact, platforms[3]));
    await assert.rejects(releaseFiles(artifact, dir), /eight platform packages/);
    await writeAsset(platforms[3], dmg);
    await writeAsset(platforms[2], Buffer.from('not an appimage'));
    await assert.rejects(releaseFiles(artifact, dir), /Type 2 AppImage/);
    await writeAsset(platforms[2], image);
    await writeAsset(platforms[7], image);
    await assert.rejects(releaseFiles(artifact, dir), /native Type 2 AppImage/);
    await writeAsset(platforms[7], armImage);
    await writeAsset(platforms[1], Buffer.from('not an RPM'));
    await assert.rejects(releaseFiles(artifact, dir), /RPM package signature/);
    await writeAsset(platforms[1], rpm);
    await writeAsset(platforms[4], Buffer.from('not a DMG'));
    await assert.rejects(releaseFiles(artifact, dir), /Invalid macOS disk image/);
    await writeAsset(platforms[4], dmg);
    await writeFile(join(artifact, `${platforms[3]}.sha256`), 'invalid');
    await assert.rejects(releaseFiles(artifact, dir), /SHA-256/);
    await writeAsset(platforms[3], dmg);
    await buildDeb(platforms[5], 'amd64');
    await assert.rejects(releaseFiles(artifact, dir), /Debian package metadata/);
    await buildDeb(platforms[5], 'arm64', '0.9.0-2');
    await assert.rejects(releaseFiles(artifact, dir), /Debian package metadata/);
    await buildDeb(platforms[5], 'arm64');
    await writeFile(join(artifact, `${platforms[0]}.sha256`), `${'0'.repeat(64)}  ${platforms[0]}\n`);
    await assert.rejects(releaseFiles(artifact, dir), /SHA-256/);
    await writeFile(join(artifact, 'Version.txt'), '0.9.1');
    await assert.rejects(releaseFiles(artifact, dir), /checked-out project/);
  } finally { await rm(dir, {recursive: true, force: true}); }
});
test('CLI cannot publish on PR or outside Actions', () => {
  for (const environment of [{GITHUB_ACTIONS: 'false'}, {GITHUB_ACTIONS: 'true', GITHUB_EVENT_NAME: 'pull_request', GITHUB_REF: 'refs/heads/main'}]) {
    const result = spawnSync(process.execPath, ['scripts/publish-release.mjs'], {env: {...process.env, ...environment}, encoding: 'utf8'});
    assert.equal(result.status, 1); assert.match(result.stderr, /restricted/);
  }
});
