FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
# Only host ABI, external Git and UI smoke-test tools; deliberately no system Qt.
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates git openssh-client desktop-file-utils binutils xvfb xauth fonts-dejavu-core \
    fontconfig xkb-data libgl1 libegl1 libglx0 libopengl0 libdrm2 libgbm1 libvulkan1 \
    && rm -rf /var/lib/apt/lists/*
