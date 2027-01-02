#!/bin/bash
# Check what the InRelease file says about dates
curl -s http://archive.ubuntu.com/ubuntu/dists/jammy-updates/InRelease | grep -i "valid\|date\|notbefore" 2>&1
echo "---"
curl -s http://archive.ubuntu.com/ubuntu/dists/jammy/InRelease | grep -i "valid\|date\|notbefore" 2>&1
echo "---"
# Check system time
date
