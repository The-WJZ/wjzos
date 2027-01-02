#!/bin/bash
# Add [check-valid-until=no] to all sources
for f in /etc/apt/sources.list /etc/apt/sources.list.d/*.list; do
  if [ -f "$f" ]; then
    sed -i 's/\[arch=/[check-valid-until=no arch=/g' "$f"
    sed -i 's/^deb /deb [check-valid-until=no] /g' "$f"
  fi
done
cat /etc/apt/sources.list
apt-get update 2>&1
echo "EXIT=$?"
