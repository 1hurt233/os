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

static inline void w_sscratch(uint64_t x) {
    __asm__ volatile("csrw sscratch, %0" :: "r"(x));
}

#endif
