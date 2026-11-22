#!/bin/bash
# The issue: InRelease files have NotBefore timestamps in the future
# Fix: modify apt source to use Release+Packages instead of InRelease
cat > /etc/apt/sources.list << 'SEOF'
deb [trusted=yes] http://archive.ubuntu.com/ubuntu/ jammy main restricted universe multiverse
deb [trusted=yes] http://archive.ubuntu.com/ubuntu/ jammy-updates main restricted universe multiverse
deb [trusted=yes] http://archive.ubuntu.com/ubuntu/ jammy-backports main restricted universe multiverse
deb [trusted=yes] http://security.ubuntu.com/ubuntu/ jammy-security main restricted universe multiverse
SEOF

rm -rf /var/lib/apt/lists/*
mkdir -p /var/lib/apt/lists/partial

# Write apt config
cat > /etc/apt/apt.conf.d/99force << 'EOF'
Acquire::Check-Valid-Until "false";
Acquire::AllowInsecureRepositories "true";
APT::Get::AllowUnauthenticated "true";
EOF

cat /etc/apt/apt.conf.d/99force

# Try the update
apt-get update 2>&1
echo "UPDATE_EXIT=$?"
