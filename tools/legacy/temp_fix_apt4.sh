#!/bin/bash
# Temporarily disable updates/security repos, install from base jammy
sed -i 's/^deb/#deb/' /etc/apt/sources.list
cat > /tmp/sources-fixed.list << 'EOF'
deb [check-valid-until=no trusted=yes] http://archive.ubuntu.com/ubuntu/ jammy main restricted universe multiverse
deb [check-valid-until=no trusted=yes] http://archive.ubuntu.com/ubuntu/ jammy-updates main restricted universe multiverse
deb [check-valid-until=no trusted=yes] http://archive.ubuntu.com/ubuntu/ jammy-backports main restricted universe multiverse
deb [check-valid-until=no trusted=yes] http://security.ubuntu.com/ubuntu/ jammy-security main restricted universe multiverse
EOF
cp /tmp/sources-fixed.list /etc/apt/sources.list
cat /etc/apt/sources.list
apt-get -o Acquire::Check-Valid-Until=false update 2>&1
echo "EXIT=$?"
