# Third-party software and data

Git Manager derives from Gittyup and GitAhead. The project retains the MIT notice for Scientific Toolworks and the Gittyup contributors in `LICENSE.md`. The command icons in `rsrc/commands` also use the project MIT license. Lucide and the Feather icons it incorporates carry ISC and MIT notices in `rsrc/lucide/LICENSE`.

## Libraries and tools

The checkout records upstream source URLs in `.gitmodules` and the exact revisions in Git submodule entries. Run `git submodule status` to list them. Scintilla 5.6.6 comes from the source archive specified in `dep/scintilla/CMakeLists.txt`. LPeg 1.1.0 is included under `dep/lpeg`.

| Component | Where to find the terms |
| --- | --- |
| libgit2 | `dep/libgit2/libgit2/COPYING` contains GPLv2 with a linking exception, plus terms for its embedded components. Its xdiff sources also carry per-file notices. |
| cmark | `dep/cmark/cmark/COPYING` identifies the terms for cmark and its constituent material. |
| Scintilla, Lexilla and Scintillua | Scintilla and Lexilla each provide `License.txt`. Scintillua provides its MIT notice in `dep/scintilla/scintillua/LICENSE`. |
| Lua and LPeg | Their MIT notices are in `licenses/lua/LICENSE` and `licenses/lpeg/LICENSE`, taken from the pinned Lua header and the LPeg manual. |
| Hunspell and MySpell | `dep/hunspell/hunspell/license.hunspell`, `license.myspell` and the accompanying `COPYING*` files cover the library. The spelling dictionaries have their own terms below. |
| OpenSSL and libssh2 | The submodules provide `LICENSE.txt` and `COPYING`, respectively. |
| Git | The Git submodule contains its GPLv2 terms in `dep/git/git/COPYING`. The Ubuntu package depends on the distribution's Git executable. |
| git-flow-next 2.1.0 | Each package includes the engine's BSD 2-Clause notice and its acknowledgements to git-flow and the AVH Edition. The engine binary also contains Go, Cobra and pflag. Their notices are in `licenses/git-flow-next/`. |
| Qt | The Ubuntu DEB links to the distribution's Qt 6 libraries. Their packages supply the applicable copyright files. The AppImage packaging script copies the copyright files for the distribution libraries and plugins it embeds. |

The install step places the project's third-party notice files and the applicable bundled-library notices alongside this document in a `licenses` directory.

## Release source and relinking

Distribute `git-manager_VERSION_source.tar.gz` alongside the matching application binaries. It contains the application sources from the release commit, the exact source revisions of its direct Git submodules and the project's CMake and build scripts. These supply the application-side materials for rebuilding and relinking with modified static libraries, including xdiff inside libgit2. The build also uses the versioned Scintilla source archive identified above.

AppImage and DMG releases bundle additional libraries and plugins from the distribution or SDK used to build them. Record exactly which builds were included and provide their applicable notices, corresponding source and required build materials. The application's source archive alone does not provide those distribution or SDK sources. Public DMG distribution is pending verification of the bundled Qt frameworks, plugins and other runtime dependencies against their notices and source availability.

## Fedora RPM license metadata

The local Fedora package's `License` field describes the application, commands, statically linked libraries, bundled Flow engine and spelling dictionaries. Fedora supplies Qt, Git, OpenSSL and libssh2 separately. The field uses local references for the following upstream notices. Installed paths in the table are relative to `/usr/share/doc/git-manager/licenses/`.

| RPM reference | Installed terms |
| --- | --- |
| `LicenseRef-Scintilla-Lexilla` | `scintilla/License.txt` and `lexilla/License.txt` reproduce Neil Hodgson's permission notice. |
| `LicenseRef-libgit2-bundle` | `libgit2/COPYING` includes GPLv2, the upstream linking exception and individual notices for embedded code. See also `libgit2/xdiff-histogram.txt`, `libgit2/xdiff-patience.txt` and `pcre/COPYING`. The separate LGPL entry in the field covers the LGPL-licensed xdiff sources. |
| `LicenseRef-MySpell` | `hunspell/license.myspell` includes the binary attribution requirement and the clause on marking modifications. |
| `LicenseRef-SCOWL-en-US` | `dictionaries/en/README_en_US.txt` records the word-list, affix and source-specific permissions for the bundled US English dictionary. |
| `LicenseRef-VERO-pt-BR` | `dictionaries/pt_BR/README_en.txt` and `dictionaries/pt_BR/README_pt_BR.txt` give the upstream LGPLv3 and Mozilla Public License wording. |

## Spelling dictionaries

The eight `.aff` and `.dic` files in `conf/dictionaries` are unmodified copies from LibreOffice's dictionary repository. Both files for each dictionary were matched by Git blob ID. The following paths are relative to the project's `licenses/dictionaries/` directory.

| Files | Primary notices | Verified source |
| --- | --- | --- |
| `de_DE_frami.*` | `de/README_de_DE_frami.txt`, `de/COPYING_GPLv2`, `de/COPYING_GPLv3` | [German dictionary](https://github.com/LibreOffice/dictionaries/tree/79fa1eebb4d852b0e933eef52e2d69da3bc850de/de) |
| `en_US.*` | `en/README_en_US.txt` contains the SCOWL source list, attributions and component terms. | [English dictionary](https://github.com/LibreOffice/dictionaries/tree/79fa1eebb4d852b0e933eef52e2d69da3bc850de/en) |
| `es_ANY.*` | `es/README_es_ANY.txt` offers GPLv3 or later, LGPLv3 or later, or MPL 1.1 or later. The license texts are in `de/COPYING_GPLv3`, `es/LGPLv3.txt` and `es/MPL-1.1.txt`. | [Spanish dictionary](https://github.com/LibreOffice/dictionaries/tree/b75fdcfc8695ba95d624d348fa580ccbc2eff9ce/es) |
| `pt_BR.*` | `pt_BR/README_en.txt` and `pt_BR/README_pt_BR.txt` describe the VERO authorship and LGPLv3 and Mozilla Public License terms. The upstream spelling notice does not specify an MPL version. | [Brazilian Portuguese dictionary](https://github.com/LibreOffice/dictionaries/tree/79fa1eebb4d852b0e933eef52e2d69da3bc850de/pt_BR) |
