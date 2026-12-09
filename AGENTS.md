# Git Manager

## Scope and communication

- Develop the existing Gittyup-based client: C++17, Qt 6, libgit2. Keep upstream attribution and licenses; do not reconsider the base without a request.
- Communicate in Ukrainian; never use Russian. Write public documentation and this file in English. Keep en/uk language registration extensible; translation work is deferred.
- This file contains current instructions only. Keep backlog entries brief: the task and its status. Put implementation/verification details in PRs, technical contracts in `docs/DEVELOPMENT.md`, and capability status in `docs/FEATURE-STATUS.md`.
- Use `git-manager-dev` for project work. Keep the LLM disclosure near the top of README; do not add AI signatures to code or commits.

## Workflow

- Record new bug reports and start implementation immediately. Delegate independent areas with medium-effort workers; keep coordination and review at high effort. Freeze sources before one central build; never overlap builds.
- Use patches and existing tools; do not use Python for routine edits. Commit complete, verified logical changes periodically. Update progress documentation last; do not delay a ready package for it.
- Test Git mutations only in disposable repositories. Never use a user's working repository as a fixture or copy private paths, remotes, or file contents into source/tests.
- Show operational failures through the shared error dialog, including preflight/background failures. Preserve specialized recovery and avoid duplicate dialogs. Normal Cancel and live input validation are not failures.
- Run focused checks for changed behavior, Git writes, and data-loss risks. Do not repeat full suites for cosmetic changes or treat skipped tests as evidence of readiness.
- Deliver an installable Ubuntu DEB with launcher and pinned Git Flow engine. Verify the packaged binary. A feature is accepted only after the user's own review.

## Build and packaging

- Development: `bash scripts/dev.sh configure`, then `bash scripts/dev.sh build --target gittyup`; run with `bash scripts/dev.sh run`. The executable is `git-manager`, but the CMake target is **gittyup**.
- Build relevant `test_*` targets before CTest. See `docs/BUILDING.md` for dependencies and focused commands. Prepare Git Flow with `scripts/setup-git-flow.sh` outside offline builds.
- `make deb:amd64`, `make rpm:arm64`, `make app:amd64`, and `make dmg:arm64` illustrate the format/architecture targets. Make is native-only and offline: no Docker, downloads, package installation, or cross-compilation. CI provisions dependencies separately.
- Keep matching source/relink archives and third-party notices with distributed binaries. Use a new application patch version for each delivered build; do not add numeric Debian revisions or overwrite published assets.
- CI uses the existing tested Ubuntu/Fedora/macOS workflows on both supported architectures. Do not migrate CI builders to Make or restore automatic release publication without a request.
- Repository visibility is owner-managed. History rewriting, force-pushes, old-release changes, and visibility changes require an explicit request.

## Workspace and Git invariants

- Preserve Main/History layouts and both repositories/branches on the left. No repository tab strip, inline commit composer, legacy single-tree workspace, hosting-provider sidebar, plugins, or external diff/merge UI.
- Before UI changes, refresh `.reference/INVENTORY.txt` and inspect relevant images. Preserve originals. Check both perspectives; screenshots must wait for actual splitter relayout.
- Keep file filters in headers, editable Working in a separate full-size diff, and metadata in History. Use one perspective toolbar toggle, configurable Search and flexible spacers. Preserve the supplied application icon and existing monochrome command-icon scope/style.
- Side-by-side diff has equal fixed halves, real lines without synthetic padding, correspondence-based scrolling, LTR editors, mirrored outer scrollbars, and action controls near the target span. Load only the active renderer.
- Keep display options separate from canonical staging snapshots. Preserve raw Working/Index bytes, modes, flags, filters, missing entries, and EOF metadata. Guard binary attributes in the backend.
- Use context-bound QObject callbacks and safe teardown. Check close/reopen with focused editors and repository handles; never let workers retain UI objects.
- Respect native Git ownership for interactive rebase, bisect, subtree and recovery. Preserve dirty/untracked/ignored data, operation journals, exact identities, Continue/Abort, and no-push guarantees. Follow detailed transaction and recovery contracts in `docs/DEVELOPMENT.md`.
- Repository groups are settings-only bookmarks. Resolve selected repositories by normalized path and stashes by fresh OID, not stale rows/indexes. Private recovery refs must stay out of ordinary history while remaining recoverable.
- Explicitly set upstream when publishing a new CLI branch. Never infer tracking from a same-named remote branch.

## Browser work

- Use Chrome DevTools MCP and its official skill with the visible personal Flatpak Chromium profile. If closed, launch `flatpak run org.chromium.Chromium` normally.
- Let the operator approve debugging connections and enter credentials. Do not inspect passwords or capture authentication entry. Diagnose connection failures; do not silently switch tools or profiles.
