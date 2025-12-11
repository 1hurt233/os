/* kernel/link_app.S */

    .align 3
    .section .data
    .global _num_app
_num_app:
    .quad 9
    .quad app_0_start
    .quad app_1_start
    .quad app_2_start
    .quad app_3_start
    .quad app_4_start
    .quad app_5_start
    .quad app_6_start
    .quad app_7_start
    .quad app_8_start
    .quad app_8_end

    .global _app_names
_app_names:
    .string "ch5b_initproc"
    .string "ch5b_user_shell"
    .string "ch5b_exit"
    .string "ch5b_forktest_simple"
    .string "ch5b_forktest"
    .string "app0"
    .string "app1"
    .string "app_test_open"
    .string "app2"

    .section .data
    .global app_0_start
    .global app_0_end
app_0_start:
    .incbin "/home/os/Desktop/workplace/hurtos/user/target/ch5b_initproc.bin"
app_0_end:

    .section .data
    .global app_1_start
    .global app_1_end
app_1_start:
    .incbin "/home/os/Desktop/workplace/hurtos/user/target/ch5b_user_shell.bin"
app_1_end:

    .section .data
    .global app_2_start
    .global app_2_end
app_2_start:
    .incbin "/home/os/Desktop/workplace/hurtos/user/target/ch5b_exit.bin"
app_2_end:

    .section .data
    .global app_3_start
    .global app_3_end
app_3_start:
    .incbin "/home/os/Desktop/workplace/hurtos/user/target/ch5b_forktest_simple.bin"
app_3_end:

    .section .data
    .global app_4_start
    .global app_4_end
app_4_start:
    .incbin "/home/os/Desktop/workplace/hurtos/user/target/ch5b_forktest.bin"
app_4_end:

    .section .data
    .global app_5_start
    .global app_5_end
app_5_start:
    .incbin "/home/os/Desktop/workplace/hurtos/user/target/app0.bin"
app_5_end:

    .section .data
    .global app_6_start
    .global app_6_end
app_6_start:
    .incbin "/home/os/Desktop/workplace/hurtos/user/target/app1.bin"
app_6_end:

    .section .data
    .global app_7_start
    .global app_7_end
app_7_start:
    .incbin "/home/os/Desktop/workplace/hurtos/user/target/app_test_open.bin"
app_7_end:

    .section .data
    .global app_8_start
    .global app_8_end
app_8_start:
    .incbin "/home/os/Desktop/workplace/hurtos/user/target/app2.bin"
app_8_end:
