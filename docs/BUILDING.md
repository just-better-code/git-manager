# Building Git Manager

## Linux development build

The supported baseline is Ubuntu 24.04, C++17, CMake 3.19+, and Qt 6.4+. The
application uses system Git, OpenSSL, and libssh2, with pinned source dependencies
from the Git submodules. Python 3 runs the package verifier.

```sh
sudo apt install build-essential cmake ninja-build pkg-config git python3 curl \
  qt6-base-dev qt6-5compat-dev qt6-svg-dev qt6-tools-dev qt6-tools-dev-tools \
  libssl-dev libssh2-1-dev zlib1g-dev desktop-file-utils dpkg-dev
git submodule update --init --depth 1
bash scripts/setup-git-flow.sh
bash scripts/dev.sh configure -DUSE_SYSTEM_QT=ON
bash scripts/dev.sh build --target gittyup
bash scripts/dev.sh run /path/to/repository
```

The CMake target is `gittyup`; its executable is `build/release/git-manager`.
Do not use `--target git-manager`, which can leave an existing executable stale
with a Makefile generator. Git Flow setup verifies and installs the pinned engine
in `build/tools/`.

## Package targets

The root Makefile provides `make format:architecture`. `amd64` means x86-64,
`arm64` means AArch64, and `app` means AppImage.

| Format | x86-64 | ARM64 | Build environment |
| --- | --- | --- | --- |
| DEB | `make deb:amd64` | `make deb:arm64` | Native Ubuntu/Debian family |
| Fedora RPM | `make rpm:amd64` | `make rpm:arm64` | Native Fedora |
| AppImage | `make app:amd64` | `make app:arm64` | Native Ubuntu 24.04 |
| macOS DMG | `make dmg:amd64` | `make dmg:arm64` | Native macOS of that architecture |

Every target checks the current operating system and architecture. These commands
do not run containers, install dependencies, download tools, fetch submodules, or
cross-compile. Use the matching native runner in CI and provision it separately.
**Commit your changes before invoking a package target.** Packaging requires a
clean checkout with its exact pinned submodules. Outputs go to `build/packages/`.

Prepare the build dependencies listed above, a native git-flow-next 2.1.0 binary
and its license in `build/tools/`, and the Scintilla 5.6.6 source archive before
running `make`. `scripts/setup-git-flow.sh` can prepare the engine as a separate,
network-enabled provisioning step; it is never called by a Make target.

Set `SCINTILLA_ARCHIVE` to the prepared `scintilla566.tgz`, or place it in
`build/tools/`. Its SHA-256 must be
`b6b08598c68fac90990d010c1142494d707530602b5320753274d045c2b02189`.
Keep matching extracted sources in `dep/scintilla/scintilla`, set
`SCINTILLA_SOURCE_DIR`, or reuse an existing CMake source cache. The helper
compares them with the verified archive and configures FetchContent in fully
disconnected mode. [Pinned source archive](https://downloads.sourceforge.net/project/scintilla/scintilla/5.6.6/scintilla566.tgz)

For AppImage packaging, provision the pinned AppImage tools beforehand in
`build/tools/` or `APPIMAGE_TOOLS_DIR`: `appimagetool-x86_64.AppImage` and
`runtime-x86_64`, or their `aarch64` equivalents. The packaging script checks
their pinned digests and uses only these local files in Make's offline mode.

The corresponding `git-manager_VERSION_source.tar.gz` and checksum contain the
application, direct submodule sources, Scintilla, build scripts, and revision
manifests used for that package. `make source` exports the same source kit
without compiling; it requires the prepared Scintilla archive, but no SDK or
engine. Keep this source kit with any public binary distribution.

For native macOS packaging, install Xcode Command Line Tools, Homebrew build
dependencies, GNU tar (`brew install gnu-tar`), and a Qt 6.8.3 SDK including
`qt5compat`. Set `MACOS_QT_ROOT` to that SDK. The script uses Homebrew `openssl@3`
and `libssh2`. The DMG uses ad-hoc signing, without Developer ID or notarization;
it cannot be built on Linux. Check the additional redistribution requirements
in the [third-party notices](THIRD-PARTY.md) before publishing bundled libraries.

Package filenames use the CMake version. Do not reuse a released version for
different bytes. CI invokes the existing Ubuntu, Fedora and macOS builders on
x86-64 and ARM64.

## Checks

Build the relevant test executables before running CTest, for example:

```sh
cmake --build build/release --parallel 2 --target \
  test_PullRebase test_OperationErrors test_CommitPublication
ctest --test-dir build/release --output-on-failure \
  -R '^(PullRebase|OperationErrors|CommitPublication)$'
```

`bash scripts/dev.sh test` builds and runs the full test set. Some upstream
fixtures require network access. Qt tests use the offscreen platform. Use only
disposable repositories for tests that change Git state.

For a native Ubuntu build:

```sh
bash scripts/dev.sh package
bash scripts/dev.sh verify-package build/packages/git-manager_VERSION_amd64.deb
```

Replace `VERSION` with the generated version. The verifier extracts the package,
checks runtime libraries, launcher and engine, launches the packaged application
with isolated settings, and simulates installation without installing on the host.
`scripts/package-compatible.sh verify PACKAGE.deb` performs an actual installation
and X11 startup in a disposable Ubuntu 24.04 container.

```sh
bash scripts/scan-secrets.sh
node --test scripts/test-release.mjs
```

Secret scanning uses pinned, checksum-verified Gitleaks on Linux x86-64 and ARM64. It scans
locally reachable history with one narrow exception for a fixed test identifier.
It does not inspect GitHub PR caches, release attachments, or Actions logs.
[Release process](RELEASING.md)
