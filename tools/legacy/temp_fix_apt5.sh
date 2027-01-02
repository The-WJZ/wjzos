#!/bin/bash
# Fix: remove cached InRelease files that have future timestamps
rm -f /var/lib/apt/lists/*InRelease
rm -f /var/lib/apt/lists/*Release
rm -f /var/cache/apt/pkgcache.bin
rm -f /var/cache/apt/srcpkgcache.bin
apt-get update 2>&1
echo "EXIT=$?"
