# Publication preparation and history-cleanup plan

## Status

Preparation branch: `chore/publication-readiness`. Repository visibility is still
private. No history rewrite, force-push, release deletion, or visibility change
has been performed as part of this preparation. This plan requires a separate
approval before those operations.

The audit started from `ec617769`. It covered 2,359 locally reachable commits
and 8,291 unique file-content objects. Gitleaks 8.30.1 scanned the reachable
history with its default rules. Its only finding was a fixed, non-secret test
identifier; the configuration excludes only that literal in that one test file.
The resulting scan passes. This does not prove that every kind of private data
is absent, and does not cover hosting caches or binary attachments.

## Findings addressed in the preparation branch

- Public-facing documentation is in English. Historical engineering journals
  remain in Ukrainian and are linked as development records.
- Current backlog entries no longer identify unrelated working repositories,
  local crash-dump identifiers, or examples of their commits. Inkscape export
  paths were removed from two SVG files without changing their artwork.
- Upstream copyright and MIT terms are retained. Component and dictionary
  notices are installed by the common packaging component. All ten direct
  submodule revisions are available from their public upstream repositories.
- Native packaging targets produce matching source/relink materials. The
  release contract also requires the source archive and its checksum.
- A native Ubuntu 24.04 `make deb:amd64` build passed with networking disabled.
  The package contains 29 dependency/license notice files; dictionary notices
  were compared with their restored sources. Other native platforms have only
  had dispatch/preflight and source-export checks in this preparation.
- Optional author-avatar requests use HTTPS. The privacy documentation explains
  Git remote, avatar, and optional commit-generation network activity.

## History that still needs cleaning

The fork's commits contain a personal author address rather than a GitHub noreply
address. Earlier backlog versions include private working-repository references
and local machine information. Editing the current files or adding `.mailmap`
does not change their historical objects.

At inventory time, GitHub advertised branches `main` and `feature/small-fixes`,
tags `v0.9.5` and `v0.9.17`, two releases, and five closed pull requests. The
preparation branch and any additional refs created later must also be included
in a fresh inventory before rewriting. Local stashes and private recovery refs
are not candidates for publication and must not be deleted as cleanup fixtures.

## Proposed sequence — no remote mutation yet

1. Freeze repository writes for the cleanup window. Record exact remote branch
   and tag OIDs, protections, release metadata, PR references, Actions runs and
   artifacts. Save a private mirror/bundle and release attachments outside the
   public working tree. Verify restoration before changing any ref.
2. Rehearse in an isolated mirror. Preserve public upstream commits and their
   attribution. Replace only the fork author's private address with an approved
   GitHub noreply identity. Remove the historical private backlog from rewritten
   fork commits, then restore the sanitized current backlog in the new history.
   This avoids keeping private strings in overlooked historical variants.
3. Inventory every changed branch and tag and record its old/new mapping.
   Compare the final source trees, rerun secret/privacy scans, and confirm that
   dependency revisions and build inputs are preserved. Signed commits/tags can
   lose their signatures when rewritten; review that effect explicitly.
4. Decide how to retire the two old releases and their assets. Do not move a
   published tag or overwrite a published asset silently. Existing packages do
   not acquire the new notices retroactively. Rebuild a new version from the
   cleaned history with matching corresponding-source materials.
5. Present the exact affected refs, backups, old releases, and verification
   results for approval. Only then update approved writable refs, each guarded
   by its expected old OID. Do not run an unrestricted mirror push.
6. Resolve GitHub's read-only PR refs and cached commit views. A branch/tag rewrite
   alone cannot remove them. Ask GitHub Support whether it will purge the affected
   data; support does not promise removal of information it deems non-sensitive.
   If those views still expose unacceptable data, keep this repository private
   and revisit the clean-repository option rather than claim it is sanitized.
7. Review or retire old Actions logs and artifacts before opening the repository:
   they become public with it. Review release descriptions, issues, PR text and
   attachments separately from Git blobs. Give collaborators instructions to
   discard old clones or carefully migrate local work without reintroducing it.
8. After those checks, obtain approval for the actual visibility change. Enable
   available secret-scanning/push-protection and private vulnerability reporting
   settings, and verify their operation. Do not restore the full build matrix
   without the maintainer's separate request.

GitHub documents [history removal and its limitations](https://docs.github.com/en/authentication/keeping-your-account-and-data-secure/removing-sensitive-data-from-a-repository)
and [the effects of changing repository visibility](https://docs.github.com/en/repositories/managing-your-repositorys-settings-and-features/managing-repository-settings/setting-repository-visibility).

## Remaining release conditions

The maintainer must confirm the rights to redistribute the supplied application
icon. Notices are not permission to use an asset of unknown provenance.

For public binaries, verify the final packaged notices and matching source kit.
The source kit supplies application and bundled-source rebuild/relink inputs;
it does not by itself supply the corresponding source or notices for externally
provided Qt SDK frameworks and all runtime libraries embedded by DMG/AppImage.
Complete that inventory before distributing those formats publicly.

The previous Ubuntu-only GitHub run was prevented from starting by an account
payments/spending-limit error. Local checks do not establish a successful cloud
run. The CI build matrix remains Ubuntu x86-64 only and automatic publication is
paused.
