/*
 * py.h — 内核里的 Python 解释器 (MiniPy)
 *
 * 提供 `python`/`py` 命令: 运行 .py 脚本或 -c 内联代码。
 * 解释器是自研的子集实现, 只依赖内核自带的 malloc/console/VFS。
 */

#ifndef WJZKERNEL_PY_H
#define WJZKERNEL_PY_H

/* 运行一个源文件 (VFS 路径)。返回 0 = 正常, -1 = 出错, -2 = 文件打不开。 */
int WJZKernel_py_run_file(const char *path);

/* 运行一段内联源码。返回 0 = 正常, -1 = 语法/运行时错误。 */
int WJZKernel_py_run_source(const char *src, int len, const char *name);

/* 跑内置演示脚本 (没给参数时用)。 */
int WJZKernel_py_demo(void);

#endif /* WJZKERNEL_PY_H */
