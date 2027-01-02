#!/bin/bash
# Force ntpdate or hwclock to fix time
# First check what's available
which ntpdate 2>/dev/null || which chronyc 2>/dev/null || which timedatectl 2>/dev/null || echo "none"
# Try to sync time from Windows host
hwclock -s 2>/dev/null
date
# Alternative: use /proc
cat /proc/net/if_inet6 2>/dev/null | head -1
# Check if wsl -- is available for time sync
echo "Try: wsl --shutdown and restart"
