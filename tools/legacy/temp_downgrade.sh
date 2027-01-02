#!/bin/bash
# Mass downgrade all packages that have version conflicts
apt-get install -y --allow-downgrades \
  libc6=2.35-0ubuntu3 \
  gcc-12-base=12-20220319-1ubuntu1 \
  libgcc-12-dev=12-20220319-1ubuntu1 \
  gcc-12=12-20220319-1ubuntu1 \
  g++-12=12-20220319-1ubuntu1 \
  libstdc++-12-dev=12-20220319-1ubuntu1 \
  zlib1g=1:1.2.11.dfsg-2ubuntu9 \
  libfribidi0=1.0.8-2ubuntu3 \
  libpcre2-8-0=10.39-3build1 \
  libpcre3=2:8.39-13build5 \
  libudev1=249.11-0ubuntu3 \
  libglib2.0-0=2.72.4-0ubuntu2 \
  2>&1
echo "DOWNGRADE_EXIT=$?"
