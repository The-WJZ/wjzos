#!/bin/bash
export PATH=/mingw64/bin:/usr/bin:/bin:$PATH
echo "=== ld -V ==="
ld -V 2>&1 | tr '\n' ' ' | head -c 600; echo
echo "=== try elf emulation ==="
ld -m elf_x86_64 -T /dev/null -o /tmp/e.elf /tmp/x.o 2>&1 | head -3
echo "=== objcopy formats (elf?) ==="
objcopy --info 2>&1 | head -6
