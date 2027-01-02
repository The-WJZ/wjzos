#!/bin/bash
# Since WSL1 can't set clock, and updates/security repos have future-timestamp issue
# Let's try to manually install libc6-dev and other critical packages
# from the base repo first

# Check if libc6-dev exists in base repo
apt-cache showpkg libc6-dev 2>&1 | head -5
echo "---"
apt-cache policy libc6-dev 2>&1
echo "==="
# Check what's already installed
dpkg -l | grep -E "^ii" | awk '{print $2}' | head -30
