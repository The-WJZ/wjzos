#!/bin/bash
echo 'Acquire::Check-Valid-Until "false";' > /etc/apt/apt.conf.d/99nocache
apt-get update -o Acquire::Check-Valid-Until=false 2>&1
echo "EXIT_CODE=$?"
