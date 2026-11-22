#!/usr/bin/env python3
"""
WJZOS Python 示例应用
演示 WPK 多语言运行时系统
"""
import sys
import platform

def main():
    print("╔══════════════════════════════════════╗")
    print("║   WJZOS Python 示例应用 v1.0        ║")
    print("╚══════════════════════════════════════╝")
    print()
    print(f"  Python: {sys.version}")
    print(f"  平台:   {platform.platform()}")
    print(f"  架构:   {platform.machine()}")
    print()
    print("  ✓ WPK 多语言运行时系统工作正常！")
    print()

    if len(sys.argv) > 1:
        print(f"  参数: {' '.join(sys.argv[1:])}")

if __name__ == "__main__":
    main()
