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
data = urllib.request.urlopen(base + name, timeout=60).read()
checksums = urllib.request.urlopen(base + f'git-flow-next-v{version}-checksums.txt', timeout=60).read().decode()
expected = next(line.split()[0] for line in checksums.splitlines() if line.split()[-1].lstrip('*') == name)
if hashlib.sha256(data).hexdigest() != expected:
    raise SystemExit('Checksum mismatch; executable was not installed.')
license_text = urllib.request.urlopen(
    f'https://raw.githubusercontent.com/gittower/git-flow-next/v{version}/LICENSE', timeout=60
).read()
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
