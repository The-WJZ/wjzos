# WJZOS Native Compositor — Dockerfile
# 构建和测试环境
#
# 用法:
#   docker build -t wjzos-build .
#   docker run --rm -v $(pwd):/src wjzos-build meson setup build
#   docker run --rm -v $(pwd):/src wjzos-build ninja -C build
#   docker run --rm -v $(pwd):/src wjzos-build ./test.sh headless

FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive

# 安装依赖
RUN apt-get update && apt-get install -y \
    meson \
    ninja-build \
    gcc \
    g++ \
    pkg-config \
    wayland-protocols \
    libwayland-dev \
    libdrm-dev \
    libgbm-dev \
    libinput-dev \
    libegl-dev \
    libgles-dev \
    libxkbcommon-dev \
    libudev-dev \
    libjson-glib-dev \
    libcairo2-dev \
    libpixman-1-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src

CMD ["/bin/bash"]
