#!/bin/bash
# The issue: WSL1 system clock is ~6 hours behind the Ubuntu archive server
# The InRelease Date is Aug 31 07:22 UTC, but our clock shows 01:53 UTC
# So apt thinks the file is from the future

# Sync time by reading Windows registry
# Windows stores UTC time in registry
REG_TIME=$(cmd.exe /c "echo %DATE% %TIME%" 2>/dev/null)
echo "Windows time: $REG_TIME"

# Try to manually set the date using 'date' command
# The correct UTC time should be around Aug 31 08:00 UTC based on the repo files
# Let's just try setting the clock forward
date -s "$(date -d '+6 hours' '+%Y-%m-%d %H:%M:%S')" 2>&1
echo "New time: $(date)"

# Now try apt update
apt-get update 2>&1
echo "UPDATE_EXIT=$?"
