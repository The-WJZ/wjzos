#!/bin/bash
sed -i 's/^deb /deb [check-valid-until=no] /' /etc/apt/sources.list
grep '^deb' /etc/apt/sources.list
apt-get update 2>&1
echo "EXIT=$?"
