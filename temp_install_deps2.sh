#!/bin/bash
# Only use base jammy repos, not updates/security
cat > /etc/apt/sources.list << 'SEOF'
deb [trusted=yes] http://archive.ubuntu.com/ubuntu/ jammy main restricted universe multiverse
deb [trusted=yes] http://archive.ubuntu.com/ubuntu/ jammy-backports main restricted universe multiverse
SEOF

rm -rf /var/lib/apt/lists/*
mkdir -p /var/lib/apt/lists/partial

apt-get update 2>&1
echo "UPDATE_EXIT=$?"

DEBIAN_FRONTEND=noninteractive apt-get install -y \
  gcc g++ make \
  meson ninja-build pkg-config \
  libgtk-4-dev libadwaita-1-dev \
  libwayland-dev wayland-protocols \
  libxkbcommon-dev libinput-dev \
  libpixman-1-dev libdrm-dev libgbm-dev \
  libegl-dev libgles-dev \
  libcairo2-dev libfontconfig-dev libfreetype-dev libpng-dev \
  libjson-glib-dev \
  libzstd-dev liblzma-dev zlib1g-dev \
  nasm \
  2>&1
echo "INSTALL_EXIT=$?"
