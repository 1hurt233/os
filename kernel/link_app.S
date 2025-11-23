/* kernel/link_app.S */

    .align 3
    .section .data
    .global _num_app
_num_app:
    /* 应用数量：这里是 2 个，按实际修改 */
    .quad 2
    /* 下面是 app_0_start, app_1_start, app_1_end */
    .quad app_0_start
    .quad app_1_start
    .quad app_1_end

    .section .data
    .global app_0_start
    .global app_0_end
app_0_start:
    .incbin "/home/os/Desktop/hurtos/user/target/app0.bin"
app_0_end:

    .section .data
    .global app_1_start
    .global app_1_end
app_1_start:
    .incbin "/home/os/Desktop/hurtos/user/target/app1.bin"
app_1_end:
