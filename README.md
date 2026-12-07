# Git Manager

Git Manager is an experimental graphical Git client for Linux based on Gittyup. The Main perspective puts working tree changes, staged files, and a side-by-side diff above the commit graph. Switch to History to inspect a commit, its changed files, and its diff. Both perspectives keep repositories and branches on the left.

> Git Manager's changes to the original Gittyup codebase were developed with the help of large language models (LLMs), primarily Codex.

## Working with changes

- Compare files side by side or in a unified diff. Stage or unstage individual changes, edit the index, or double-click a changed text file to edit the working copy in a separate diff window.
- Create or amend commits, fetch, pull, push, merge, rebase, cherry-pick, and stash changes. Resolve conflicts in the built-in editor.
- Configure Git Flow in **Branch → Git Flow**. Choose the Full or Light preset, branch prefixes, and remote. Use **Start Feature** to create a branch, **Integrate** to bring in parent changes, and **Finish Feature** to merge, squash, or rebase the result. Push separately when ready.

The interface supports English and a partial Ukrainian translation. Untranslated strings appear in English.

## Install on Ubuntu

For Ubuntu 24.04 on x86-64, choose a package ending in `_amd64.deb`. The release page lists the files available for each published version. [Git Manager releases](https://github.com/just-better-code/git-manager/releases)

Save the DEB in a directory of its own and run this command there.

```sh
sudo apt install ./git-manager_*_amd64.deb
```

Open **Git Manager** from the application menu or run `git-manager`. The package includes the git-flow-next engine.

CI is configured to build DEB and AppImage packages for Ubuntu 24.04 on x86-64. Successful package builds attach the verified files under **Artifacts**. Automatic release publication is paused. [GitHub Actions runs](https://github.com/just-better-code/git-manager/actions/workflows/build.yml)

## Build from source

Git Manager uses C++17, Qt 6, and libgit2. The build guide covers dependencies, submodules, the Git Flow engine, and local builds. [Build guide](docs/BUILDING.md) · [Contributing](CONTRIBUTING.md)

With dependencies already prepared, use `make deb:amd64`, `make deb:arm64`,
`make rpm:amd64`, `make app:amd64`, or the corresponding `dmg` targets. Make
builds only for the current native platform and architecture and never downloads
or installs dependencies. See the build guide for all targets and prerequisites.

## Credits and licenses

Git Manager is based on Gittyup, a continuation of GitAhead. The project retains the upstream MIT license and copyright notices. [Gittyup](https://github.com/Murmele/Gittyup) · [MIT license](LICENSE.md)

The interface uses Lucide icons based on Feather, alongside project-specific command icons. [Third-party notices](docs/THIRD-PARTY.md) · [Command icons](rsrc/commands/README.md)

[Privacy and network activity](docs/privacy.md) · [Security policy](SECURITY.md)
