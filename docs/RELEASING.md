# GitHub releases

## Current status

Automatic publication is paused. The active workflow builds and verifies only
Ubuntu x86-64 DEB and AppImage packages, uploaded as Actions artifacts. The
Fedora, ARM64, and macOS reusable workflows are not called. Keep this configuration
until the maintainer requests a full matrix.

The release helper requires all eight platform packages, the matching source
archive, their SHA-256 files, and `Version.txt` (19 files): DEB, RPM and AppImage
for x86-64 and ARM64, plus DMG for Intel and Apple Silicon. It refuses a partial
set and validates the source archive's commit and submodule revision manifest.
Publication must also deliver applicable dependency notices and source materials.
Do not weaken the artifact contract to publish a partial set implicitly.

The single-DEB process below is retained as historical context; its artifact
description is superseded by the eight-package contract.

## Historical publication process

The `Git Manager` workflow builds, tests and verifies the Ubuntu package first. A
push to `main` publishes a release only after both `ubuntu` and `release-contract`
succeed. Pull requests, other branches, manually dispatched runs and tag pushes
never publish. The release job downloads the successful build's artifact by its
immutable artifact ID in the same workflow run; it does not rebuild the package
or download another run's latest artifact.

`Version.txt` must match the checked-out CMake project version `X.Y.Z`. This app
version defines the tag `vX.Y.Z`. New `.deb` packages use that same version without
a separate numeric Debian revision; increment the app's patch version for the
next delivery. The helper still recognizes historical package revisions for
retries of their original artifacts. The package's filename,
Package, Version and Architecture metadata must agree. The artifact must contain
exactly one amd64 `.deb`, its matching `.sha256` file and `Version.txt`.

`scripts/publish-release.mjs` creates a tag at the exact successful commit, creates
a draft release, uploads and verifies all three assets, then publishes the draft.
It never moves a tag, deletes an asset or overwrites bytes. An existing matching
tag/release is accepted only when all asset names, sizes and SHA-256 digests agree.
A different commit under the same version fails visibly: choose the intended
version in CMake before another release commit. A Debian revision does not create
a new app tag and cannot replace an already published package.

For an upload failure, rerun the failed release job so it uses the original
verified artifact. The helper resumes a matching draft and retains already
uploaded assets. A full workflow rerun can rebuild different package bytes; it
will refuse to replace existing assets. Expired or removed build artifacts require
a new verified build and a new release version when a published release already
exists. Published releases missing assets are also refused rather than silently
modified.

Before adding missing assets to a draft, the helper verifies every existing asset.
A conflicting later asset therefore refuses the attempt without first adding
earlier missing files to that draft.

Only the release job receives `contents: write`. It uses the repository's
`GITHUB_TOKEN`, whose tag/release events do not trigger recursive workflow runs.
All Actions dependencies are pinned to full official commit SHAs. No personal
access token or external release action is required.

The helper enforces immutability for its own operations. For GitHub to prevent
people or other integrations from moving release tags or changing assets, enable
**immutable releases** in the repository settings before publishing. The
draft/upload/publish sequence is compatible with that setting; enabling it is a
repository administration step, not something this workflow changes.

Local contract verification makes no network requests or external writes:

```sh
node --test scripts/test-release.mjs
actionlint .github/workflows/build.yml
```

The tests cover first publication, exact retry, interrupted draft recovery,
matching annotated tags, concurrent tag creation, conflicting tags/assets,
published-release protection, actual Debian package metadata/checksums/revisions,
and rejection of PR/local publishing. The first real main run still needs to
confirm GitHub token/tag rules, artifact transfer, upload and publication in the
repository's actual configuration.

The local contract suite currently has 10 passing tests, and the workflow passes
actionlint. This is sufficient to proceed to feature-branch CI; it is not evidence
of a successful GitHub publication. On the feature push, check that `ubuntu` and
`release-contract` succeed, the verified package artifact is available, and
`release` is skipped. Before merging, review the generated package metadata,
Version.txt and SHA-256 sidecar from that exact commit.

After the first successful main publication, verify that `vX.Y.Z` resolves to the
workflow commit and that the release contains exactly the verified `.deb`, its
SHA-256 sidecar and Version.txt with matching bytes. Rerunning only the release
job against its original artifact should succeed without replacing tags/assets
or starting another build. Until that main run is observed, B065's real GitHub
publication remains unverified.

Official references:

- [GitHub token permissions](https://docs.github.com/en/actions/tutorials/authenticate-with-github_token)
- [Token events and recursive workflows](https://docs.github.com/en/actions/how-tos/write-workflows/choose-when-workflows-run/trigger-a-workflow)
- [Immutable releases and draft publication](https://docs.github.com/en/code-security/concepts/supply-chain-security/immutable-releases)
- [Official download-artifact action](https://github.com/actions/download-artifact)
- [GitHub releases REST API](https://docs.github.com/en/rest/releases/releases)
