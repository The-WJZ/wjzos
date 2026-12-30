/* app_stub.S —— 独立 GUI 应用进程入口
 * 编译时 -DAPP_ID=0 -DAPP_MAIN=wjz_app_files_main
 * 内核以用户栈顶进入 _start；先对齐 16 字节，再初始化 GUI 客户端并运行应用主函数。
 */
.section .text
.globl _start
.type _start, @function
_start:
    xor %rbp, %rbp
    and $-16, %rsp
    mov $APP_ID, %edi
    call wjz_gui_client_init
    call APP_MAIN
    xor %edi, %edi
    call wjz_user_exit
1:
    hlt
    jmp 1b
.size _start, . - _start