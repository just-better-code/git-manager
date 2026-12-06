#!/usr/bin/env bash
set -euo pipefail
project_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
python3 - "$project_dir" <<'PY'
import hashlib
import io
import pathlib
import platform
import sys
import tarfile
import time
import urllib.error
import urllib.request

version = '2.1.0'
systems = {'Linux': 'linux', 'Darwin': 'darwin'}
architectures = {'x86_64': 'amd64', 'aarch64': 'arm64', 'arm64': 'arm64'}
try:
    system = systems[platform.system()]
    arch = architectures[platform.machine()]
except KeyError:
    raise SystemExit('Install git-flow-next manually: https://git-flow.sh/docs/installation/')
name = f'git-flow-next-v{version}-{system}-{arch}.tar.gz'
base = f'https://github.com/gittower/git-flow-next/releases/download/v{version}/'

def download(url):
    for attempt in range(4):
        try:
            with urllib.request.urlopen(url, timeout=60) as response:
                return response.read()
        except (urllib.error.URLError, TimeoutError, ConnectionError) as error:
            if isinstance(error, urllib.error.HTTPError) and error.code not in (408, 429, 500, 502, 503, 504):
                raise
            if attempt == 3:
                raise
            print(f'Download failed ({error}); retrying {url} ({attempt + 1}/3).', file=sys.stderr, flush=True)
            time.sleep(2 ** (attempt + 1))

data = download(base + name)
checksums = download(base + f'git-flow-next-v{version}-checksums.txt').decode()
expected = next(line.split()[0] for line in checksums.splitlines() if line.split()[-1].lstrip('*') == name)
if hashlib.sha256(data).hexdigest() != expected:
    raise SystemExit('Checksum mismatch; executable was not installed.')
license_text = download(f'https://raw.githubusercontent.com/gittower/git-flow-next/v{version}/LICENSE')
directory = pathlib.Path(sys.argv[1]) / 'build' / 'tools'
directory.mkdir(parents=True, exist_ok=True)
(directory / 'git-flow-LICENSE').write_bytes(license_text)
with tarfile.open(fileobj=io.BytesIO(data)) as archive:
    member = next(m for m in archive.getmembers() if pathlib.PurePosixPath(m.name).name == 'git-flow' and m.isfile())
    target = directory / 'git-flow'
    temporary = directory / 'git-flow.download'
    temporary.write_bytes(archive.extractfile(member).read())
    temporary.chmod(0o755)
    temporary.replace(target)
    # Preserve the third-party license alongside the development binary.
    for member in archive.getmembers():
        if member.isfile() and pathlib.PurePosixPath(member.name).name.lower().startswith('license'):
            (directory / 'git-flow-LICENSE').write_bytes(archive.extractfile(member).read())
print(f'Installed git-flow-next {version}: {target}')
PY
"$project_dir/build/tools/git-flow" version
