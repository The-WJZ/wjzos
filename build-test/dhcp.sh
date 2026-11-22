#!/bin/bash
# DHCP 客户端主机单测
export PATH=/mingw64/bin:/usr/bin:/bin:$PATH
cd /e/wjzos/build-test || exit 1

cp ../WJZKernel/dhcp.c dhcp_copy.c || exit 1
gcc -std=c17 -O1 -Wall -Wextra \
    -I fake -I ../WJZKernel \
    dhcp_test.c -o dhcp_test.exe 2>&1 | head -30
echo "gcc rc=${PIPESTATUS[0]}"
[ -f dhcp_test.exe ] && ./dhcp_test.exe
