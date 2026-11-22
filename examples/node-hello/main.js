#!/usr/bin/env node
/**
 * WJZOS Node.js 示例应用
 * 演示 WPK 多语言运行时系统
 */

const os = require('os');

console.log(`
╔══════════════════════════════════════╗
║   WJZOS Node.js 示例应用 v1.0       ║
╚══════════════════════════════════════╝

  Node.js: ${process.version}
  平台:    ${os.platform()} ${os.release()}
  架构:    ${os.arch()}
  内存:    ${Math.round(os.totalmem() / 1024 / 1024)} MB

  ✓ WPK 多语言运行时系统工作正常！
`);

if (process.argv.length > 2) {
    console.log(`  参数: ${process.argv.slice(2).join(' ')}`);
}
