// kernel/csr.h
#ifndef __CSR_H__
#define __CSR_H__

#include <stdint.h>

static inline uint64_t r_sstatus(void) {
    uint64_t x;
    __asm__ volatile("csrr %0, sstatus" : "=r"(x));
    return x;
}

static inline void w_sstatus(uint64_t x) {
    __asm__ volatile("csrw sstatus, %0" :: "r"(x));
}

static inline void w_stvec(uint64_t x) {
    __asm__ volatile("csrw stvec, %0" :: "r"(x));
}

static inline uint64_t r_scause(void) {
    uint64_t x;
    __asm__ volatile("csrr %0, scause" : "=r"(x));
    return x;
}

static inline uint64_t r_sepc(void) {
    uint64_t x;
    __asm__ volatile("csrr %0, sepc" : "=r"(x));
    return x;
}

static inline void w_sepc(uint64_t x) {
    __asm__ volatile("csrw sepc, %0" :: "r"(x));
}

static inline uint64_t r_stval(void) {
    uint64_t x;
    __asm__ volatile("csrr %0, stval" : "=r"(x));
    return x;
}

static inline uint64_t r_sie(void) {
    uint64_t x;
    __asm__ volatile("csrr %0, sie" : "=r"(x));
    return x;
}

static inline void w_sie(uint64_t x) {
    __asm__ volatile("csrw sie, %0" :: "r"(x));
}

static inline uint64_t r_time(void) {
    uint64_t x;
    __asm__ volatile("rdtime %0" : "=r"(x));
    return x;
}

/* 修改satp以开启分页机制 */

/* 4 MODE + 16 ASID + 44 PPN    63->0 

MODE = 8 开启分页  39位虚拟地址 -> MMU -> 56位物理地址

*/
static inline uint64_t r_satp(void) {
    uint64_t x;
    __asm__ volatile("csrr %0, satp" : "=r"(x));
    return x;
}

static inline void w_satp(uint64_t x) {
    __asm__ volatile("csrw satp, %0" :: "r"(x));
}

/* 新增：刷新 TLB */
static inline void sfence_vma(void) {
    __asm__ volatile("sfence.vma zero, zero" ::: "memory");
}

static inline void w_sscratch(uint64_t x) {
    __asm__ volatile("csrw sscratch, %0" :: "r"(x));
}

#endif
