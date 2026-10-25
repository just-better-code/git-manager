// Copyright (c) 2026 Git Manager contributors. MIT License.
import {readFile, readdir, lstat} from 'node:fs/promises';
import {createHash} from 'node:crypto';
import {execFileSync} from 'node:child_process';
import {resolve, join} from 'node:path';
import {pathToFileURL} from 'node:url';

const hash = bytes => createHash('sha256').update(bytes).digest('hex');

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
  const packages = names.filter(name => name.endsWith('.deb'));
  if (packages.length !== 1) throw Error('Expected one Debian package.');
  const packageName = packages[0];
  const expected = [packageName, `${packageName}.sha256`, 'Version.txt'].sort();
  if (JSON.stringify(names) !== JSON.stringify(expected)) throw Error('Expected exactly one Ubuntu package, its SHA-256 file and Version.txt.');
  const files = [];
  for (const name of names) {
    const path = join(directory, name);
    if (!(await lstat(path)).isFile()) throw Error(`Asset must be a regular file: ${name}`);
    const bytes = await readFile(path);
    files.push({name, bytes, digest: `sha256:${hash(bytes)}`});
  }
  const packageFile = files.find(file => file.name === packageName);
  const checksum = files.find(file => file.name.endsWith('.sha256')).bytes.toString('utf8');
  if (checksum !== `${hash(packageFile.bytes)}  ${packageName}\n`) throw Error('Package SHA-256 does not match.');
  const fields = execFileSync('dpkg-deb', ['--field', join(directory, packageName), 'Package', 'Version', 'Architecture'], {encoding: 'utf8'});
  const metadata = Object.fromEntries(fields.trim().split('\n').map(line => line.split(/:\s+/, 2)));
  const revision = metadata.Version?.startsWith(`${version}-`) ? metadata.Version.slice(version.length + 1) : '';
  const compatibleVersion = metadata.Version === version || /^[0-9A-Za-z+.~]+$/.test(revision);
  if (metadata.Package !== 'git-manager' || !compatibleVersion || metadata.Architecture !== 'amd64' ||
      packageName !== `git-manager_${metadata.Version}_amd64.deb`) throw Error('Debian package metadata does not match the release.');
  execFileSync('dpkg', ['--validate-version', metadata.Version], {stdio: 'pipe'});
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
        body: `Verified Ubuntu 26.04 amd64 package from commit ${sha}.\n\nChecks and package verification: ${runURL}\n\nDownload the .deb, its SHA-256 file and Version.txt. Verify with sha256sum -c <package>.sha256.`}});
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
