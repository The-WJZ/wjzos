#!/bin/bash
# Restore sources with all repos
cat > /etc/apt/sources.list << 'SEOF'
deb [trusted=yes check-valid-until=no] http://archive.ubuntu.com/ubuntu/ jammy main restricted universe multiverse
deb [trusted=yes check-valid-until=no] http://archive.ubuntu.com/ubuntu/ jammy-updates main restricted universe multiverse
deb [trusted=yes check-valid-until=no] http://archive.ubuntu.com/ubuntu/ jammy-backports main restricted universe multiverse
deb [trusted=yes check-valid-until=no] http://security.ubuntu.com/ubuntu/ jammy-security main restricted universe multiverse
SEOF

# Clear all cached lists
rm -rf /var/lib/apt/lists/*
mkdir -p /var/lib/apt/lists/partial

# Force update
apt-get -o Acquire::Check-Valid-Until=false update 2>&1
echo "EXIT=$?"
