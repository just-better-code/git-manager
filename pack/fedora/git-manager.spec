Name:           git-manager
Version:        %{package_version}
Release:        1
Summary:        Personal Git desktop client based on Gittyup
License:        MIT AND BSD-2-Clause AND ISC
URL:            https://github.com/just-better-code/git-manager
ExclusiveArch:  x86_64 aarch64
# Runtime plugins are not covered by dynamic ELF dependency generation.
Requires:       qt6-qtbase-gui%{?_isa}
Requires:       git >= 2.43

# The Release binaries are built and staged with CMake before rpmbuild.
# Do not try to create debug packages out of the stripped binaries.
%global debug_package %{nil}

%description
Personal Git client with Main and History perspectives, side-by-side and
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
%doc %{_docdir}/git-manager/
