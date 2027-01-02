#!/bin/bash
# Downgrade all packages that have version conflicts, then install
# First, install libc6-dev from base
apt-get install -y --allow-downgrades libc6-dev 2>&1
echo "libc6-dev EXIT=$?"
# Then install the rest
DEBIAN_FRONTEND=noninteractive apt-get install -y --allow-downgrades \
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
