#!/bin/bash
# Only need minimal tools - Makefile gracefully handles missing GUI libs
# Install just gcc, make, and basic dev headers
DEBIAN_FRONTEND=noninteractive apt-get install -y --allow-downgrades \
  gcc g++ make \
  libc6-dev \
  2>&1
echo "EXIT=$?"
