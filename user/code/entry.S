/* user/entry.S */
    .section .text.entry
    .globl _start
_start:
    /* 这里简单假设栈已经由 OS 设置好了
       如果要自己设栈，可以 la sp, SOME_STACK_TOP */

    /* clear_bss(); */
    call clear_bss

    /* int code = main(); */
    call main

    /* a0 = 返回值 */
    mv a0, a0

    /* 调 sys_exit(93, a0) */
    li a7, 93          /* syscall ID = 93 */
    ecall              /* 不应该返回 */

1:  j 1b               /* 以防万一，死循环 */