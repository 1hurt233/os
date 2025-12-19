/* kernel/link_app.S */

    .align 3
    .section .data
    .global _num_app
_num_app:
    .quad 14
    .quad app_0_start
    .quad app_1_start
    .quad app_2_start
    .quad app_3_start
    .quad app_4_start
    .quad app_5_start
    .quad app_6_start
    .quad app_7_start
    .quad app_8_start
    .quad app_9_start
    .quad app_10_start
    .quad app_11_start
    .quad app_12_start
    .quad app_13_start
    .quad app_13_end

    .global _app_names
_app_names:
    .string "app_autorun_basic"
    .string "app_run_basic_musl"
    .string "ch5b_initproc"
    .string "ch5b_user_shell"
    .string "ch5b_exit"
    .string "ch5b_forktest_simple"
    .string "ch5b_forktest"
    .string "app0"
    .string "app1"
    .string "app_test_open"
    .string "app2"
    .string "app_run_basic_glibc"
    .string "app_run_ltp_musl"
    .string "app_run_ltp_glibc"

    .section .data
    .global app_0_start
    .global app_0_end
app_0_start:
    .incbin "user/target/app_autorun_basic.elf"
app_0_end:

    .section .data
    .global app_1_start
    .global app_1_end
app_1_start:
    .incbin "user/target/app_run_basic_musl.elf"
app_1_end:

    .section .data
    .global app_2_start
    .global app_2_end
app_2_start:
    .incbin "user/target/ch5b_initproc.elf"
app_2_end:

    .section .data
    .global app_3_start
    .global app_3_end
app_3_start:
    .incbin "user/target/ch5b_user_shell.elf"
app_3_end:

    .section .data
    .global app_4_start
    .global app_4_end
app_4_start:
    .incbin "user/target/ch5b_exit.elf"
app_4_end:

    .section .data
    .global app_5_start
    .global app_5_end
app_5_start:
    .incbin "user/target/ch5b_forktest_simple.elf"
app_5_end:

    .section .data
    .global app_6_start
    .global app_6_end
app_6_start:
    .incbin "user/target/ch5b_forktest.elf"
app_6_end:

    .section .data
    .global app_7_start
    .global app_7_end
app_7_start:
    .incbin "user/target/app0.elf"
app_7_end:

    .section .data
    .global app_8_start
    .global app_8_end
app_8_start:
    .incbin "user/target/app1.elf"
app_8_end:

    .section .data
    .global app_9_start
    .global app_9_end
app_9_start:
    .incbin "user/target/app_test_open.elf"
app_9_end:

    .section .data
    .global app_10_start
    .global app_10_end
app_10_start:
    .incbin "user/target/app2.elf"
app_10_end:

    .section .data
    .global app_11_start
    .global app_11_end
app_11_start:
    .incbin "user/target/app_run_basic_glibc.elf"
app_11_end:

    .section .data
    .global app_12_start
    .global app_12_end
app_12_start:
    .incbin "user/target/app_run_ltp_musl.elf"
app_12_end:

    .section .data
    .global app_13_start
    .global app_13_end
app_13_start:
    .incbin "user/target/app_run_ltp_glibc.elf"
app_13_end:
