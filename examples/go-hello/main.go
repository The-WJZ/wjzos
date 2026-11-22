// WJZOS Go 示例应用
// 演示 WPK 多语言运行时系统
package main

import (
	"fmt"
	"os"
	"runtime"
)

func main() {
	fmt.Println("╔══════════════════════════════════════╗")
	fmt.Println("║   WJZOS Go 示例应用 v1.0            ║")
	fmt.Println("╚══════════════════════════════════════╝")
	fmt.Println()
	fmt.Printf("  Go:     %s\n", runtime.Version())
	fmt.Printf("  平台:   %s/%s\n", runtime.GOOS, runtime.GOARCH)
	fmt.Printf("  CPU:    %d 核\n", runtime.NumCPU())
	fmt.Println()
	fmt.Println("  ✓ WPK 多语言运行时系统工作正常！")
	fmt.Println()

	if len(os.Args) > 1 {
		fmt.Printf("  参数: %s\n", os.Args[1:])
	}
}
