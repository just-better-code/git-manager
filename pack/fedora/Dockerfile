FROM fedora:43 AS runtime
# Do not pre-install the application's Git or Qt dependencies here. The RPM
# must pull them in on its own in a clean runtime image.
RUN dnf -y --setopt=install_weak_deps=False install \
    ca-certificates desktop-file-utils binutils xorg-x11-server-Xvfb dejavu-sans-fonts \
    && dnf clean all

FROM runtime AS builder
RUN dnf -y --setopt=install_weak_deps=False install \
    gcc gcc-c++ make cmake ninja-build pkgconf-pkg-config git python3 \
    qt6-qtbase-devel qt6-qt5compat-devel qt6-qtsvg-devel qt6-qttools-devel \
    openssl-devel libssh2-devel zlib-devel rpm-build \
    && dnf clean all
# CI mounts the checked-out repository at /source, owned by the runner.
RUN git config --system --add safe.directory /source
WORKDIR /source
