#!/bin/bash
cat > /etc/apt/sources.list << 'EOF'
deb [trusted=yes] http://archive.ubuntu.com/ubuntu/ jammy main restricted universe multiverse
deb [trusted=yes] http://archive.ubuntu.com/ubuntu/ jammy-backports main restricted universe multiverse
EOF
apt-get update 2>&1
echo "EXIT=$?"
