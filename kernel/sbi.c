/*sbi.c*/
#include "sbi.h"
#include "stdint.h"
// 加上这个声明（你现在头文件里没有）
struct sbiret sbi_ecall(int ext, int fid, unsigned long arg0,
                        unsigned long arg1, unsigned long arg2,
                        unsigned long arg3, unsigned long arg4,
                        unsigned long arg5)
{
	struct sbiret ret;

    //使用GCC的扩展语法，用于将一个值存储到RISC-V架构中的寄存器a0中。
	register uintptr_t a0 asm ("a0") = (uintptr_t)(arg0);
	register uintptr_t a1 asm ("a1") = (uintptr_t)(arg1);
	register uintptr_t a2 asm ("a2") = (uintptr_t)(arg2);
	register uintptr_t a3 asm ("a3") = (uintptr_t)(arg3);
	register uintptr_t a4 asm ("a4") = (uintptr_t)(arg4);
	register uintptr_t a5 asm ("a5") = (uintptr_t)(arg5);
	register uintptr_t a6 asm ("a6") = (uintptr_t)(fid);
	register uintptr_t a7 asm ("a7") = (uintptr_t)(ext);
	asm volatile ("ecall"
		      : "+r" (a0), "+r" (a1)
		      : "r" (a2), "r" (a3), "r" (a4), "r" (a5), "r" (a6), "r" (a7)
		      : "memory");
	ret.error = a0;
	ret.value = a1;

	return ret;
}


/**
 * sbi_console_putchar() - Writes given character to the console device.
 * @ch: The data to be written to the console.
 *
 * Return: None
 */
void sbi_console_putchar(int ch)
{
	sbi_ecall(SBI_EXT_0_1_CONSOLE_PUTCHAR, 0, ch, 0, 0, 0, 0, 0);
}

int sbi_console_getchar(void)
{
    struct sbiret ret = sbi_ecall(SBI_EXT_0_1_CONSOLE_GETCHAR,
                                  0, 0, 0, 0, 0, 0, 0);
    // 旧版 SBI 约定 a0 直接存字符或 -1，a1 为 0，所以这里用 ret.error。
    return (int)ret.error;
}

void sbi_shutdown(void)
{
    // Legacy shutdown is widely supported (OpenSBI v0.7, etc.).
    // Some newer firmwares may drop legacy shutdown, so fallback to SRST.
    struct sbiret ret = sbi_ecall(SBI_EXT_0_1_SHUTDOWN, 0, 0, 0, 0, 0, 0, 0);
    if (ret.error == SBI_ERR_NOT_SUPPORTED) {
        sbi_ecall(SBI_EXT_SRST, 0,
                  SBI_SRST_RESET_TYPE_SHUTDOWN,
                  SBI_SRST_RESET_REASON_NONE,
                  0, 0, 0, 0);
    }
    // If shutdown/reset returns, halt.
    while (1) {
        asm volatile ("wfi");
    }
}


void k_putc(char c) {
    sbi_console_putchar(c);
}

void k_puts(const char *s) {
    while (*s) k_putc(*s++);
}

void k_puthex(uintptr_t x) {

    const char *hex = "0123456789abcdef";
    k_puts("0x");
    for (int i = (sizeof(uintptr_t)*2-1); i >= 0; i--) {
        int v = (x >> (i*4)) & 0xf;
        k_putc(hex[v]);
    }
}

void sbi_set_timer(unsigned long stime_value) {
    // Prefer standard TIME extension (SBI v0.2+), fallback to legacy set_timer.
    struct sbiret ret = sbi_ecall(SBI_EXT_TIME, 0, stime_value, 0, 0, 0, 0, 0);
    if (ret.error == SBI_ERR_NOT_SUPPORTED) {
        sbi_ecall(SBI_EXT_0_1_SET_TIMER, 0, stime_value, 0, 0, 0, 0, 0);
    }
}
