FROM ubuntu:24.04 AS runtime
ENV DEBIAN_FRONTEND=noninteractive
# This stage deliberately has no development packages: installation must obtain
# every application library from the generated Debian dependencies.
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates desktop-file-utils binutils xvfb xauth fonts-dejavu-core \
    && rm -rf /var/lib/apt/lists/*

FROM runtime AS builder
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential cmake ninja-build pkg-config git python3 curl dbus-daemon dbus-bin \
    qt6-base-dev qt6-5compat-dev qt6-svg-dev qt6-tools-dev qt6-tools-dev-tools \
    libssl-dev libssh2-1-dev zlib1g-dev dpkg-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /source
