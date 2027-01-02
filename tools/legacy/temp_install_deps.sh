#!/bin/bash
DEBIAN_FRONTEND=noninteractive apt-get install -y \
  gcc g++ make \
  meson ninja-build pkg-config \
  libgtk-4-dev libadwaita-1-dev libvte-2.91-dev \
  libwayland-dev wayland-protocols \
  libxkbcommon-dev libinput-dev \
  libpixman-1-dev libdrm-dev libgbm-dev \
  libegl-dev libgles-dev \
  libcairo2-dev libfontconfig-dev libfreetype-dev libpng-dev \
  libjson-glib-dev \
  libzstd-dev liblzma-dev zlib1g-dev \
  nasm \
  2>&1
echo "EXIT=$?"
