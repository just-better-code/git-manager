Name:           git-manager
Version:        %{package_version}
Release:        1
Summary:        Graphical Git desktop client based on Gittyup
# The LicenseRef terms are mapped to the shipped upstream texts in THIRD-PARTY.md.
License:        MIT AND ISC AND BSD-2-Clause AND BSD-3-Clause AND Apache-2.0 AND LicenseRef-Scintilla-Lexilla AND LicenseRef-libgit2-bundle AND LGPL-2.1-or-later AND (MPL-1.1 OR GPL-2.0-or-later OR LGPL-2.1-or-later) AND LicenseRef-MySpell AND (GPL-2.0-only OR GPL-3.0-only) AND LicenseRef-SCOWL-en-US AND (GPL-3.0-or-later OR LGPL-3.0-or-later OR MPL-1.1+) AND LicenseRef-VERO-pt-BR
URL:            https://github.com/just-better-code/git-manager
ExclusiveArch:  x86_64 aarch64
# Runtime plugins are not covered by dynamic ELF dependency generation.
Requires:       qt6-qtbase-gui%{?_isa}
Requires:       git >= 2.43

# The Release binaries are built and staged with CMake before rpmbuild.
# Do not try to create debug packages out of the stripped binaries.
%global debug_package %{nil}

%description
Graphical Git client with Main and History perspectives, side-by-side and
unified diffs, staging, repository navigation and Git Flow, using the bundled
git-flow-next engine.

%prep

%build

%install
mkdir -p "%{buildroot}"
cp -a "%{stage_root}/." "%{buildroot}/"

%files
%{_bindir}/git-manager
%{_bindir}/gittyup-indexer
%{_bindir}/gittyup-relauncher
%{_bindir}/git-manager-commit-job
%{_libexecdir}/git-manager/
"%{_datadir}/Git Manager/"
"%{_datadir}/locale/Git Manager/"
%{_datadir}/applications/io.github.justbettercode.GitManager.desktop
%{_datadir}/icons/hicolor/512x512/apps/io.github.justbettercode.GitManager.app.png
%license %{_licensedir}/git-manager/
%dir %{_docdir}/git-manager/
%doc %{_docdir}/git-manager/README.md
%doc %{_docdir}/git-manager/DEVELOPMENT.md
%license %{_docdir}/git-manager/THIRD-PARTY.md
%license %{_docdir}/git-manager/licenses/
