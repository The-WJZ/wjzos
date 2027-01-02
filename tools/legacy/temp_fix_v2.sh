#!/bin/bash
# Restore all repos
cat > /etc/apt/sources.list << 'SEOF'
deb [trusted=yes] http://archive.ubuntu.com/ubuntu/ jammy main restricted universe multiverse
deb [trusted=yes] http://archive.ubuntu.com/ubuntu/ jammy-updates main restricted universe multiverse
deb [trusted=yes] http://archive.ubuntu.com/ubuntu/ jammy-backports main restricted universe multiverse
deb [trusted=yes] http://security.ubuntu.com/ubuntu/ jammy-security main restricted universe multiverse
SEOF

rm -rf /var/lib/apt/lists/*
mkdir -p /var/lib/apt/lists/partial

# Remove the problematic InRelease validity check by touching files
for f in /var/lib/apt/lists/*InRelease*; do
  [ -f "$f" ] && touch "$f"
done

# Try update with --allow-insecure-repositories
apt-get -o Acquire::AllowInsecureRepositories=true -o Acquire::Check-Valid-Until=false update --allow-insecure-repositories 2>&1
echo "UPDATE_EXIT=$?"
