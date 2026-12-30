/* store_pkg.c —— 应用商店专用的下载缓冲（512KB）。
 * 只链接进 store.elf；其他应用不包含这块大 BSS，保持包体小。 */
unsigned char wjz_store_pkg[512 * 1024];