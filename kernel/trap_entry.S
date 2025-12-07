
    .section .text.trampoline
    .align 2
    .globl __alltraps
    .globl __restore

/* 统一的 S 态 trap 入口 */
__alltraps:

    csrrw   sp, sscratch, sp

# now sp->*TrapContext in user space, sscratch->user stack

    # 保存通用寄存器到 TrapContext.x[]
    # x0 一般不用保存，这里为了对齐结构，直接存一下（始终为 0）
    sd      x0,  0*8(sp)
    sd      x1,  1*8(sp)
    # x2(sp) 稍后用 sscratch 里的用户栈来填
    sd      x3,  3*8(sp)
    sd      x4,  4*8(sp)
    sd      x5,  5*8(sp)
    sd      x6,  6*8(sp)
    sd      x7,  7*8(sp)
    sd      x8,  8*8(sp)
    sd      x9,  9*8(sp)
    sd      x10, 10*8(sp)
    sd      x11, 11*8(sp)
    sd      x12, 12*8(sp)
    sd      x13, 13*8(sp)
    sd      x14, 14*8(sp)
    sd      x15, 15*8(sp)
    sd      x16, 16*8(sp)
    sd      x17, 17*8(sp)
    sd      x18, 18*8(sp)
    sd      x19, 19*8(sp)
    sd      x20, 20*8(sp)
    sd      x21, 21*8(sp)
    sd      x22, 22*8(sp)
    sd      x23, 23*8(sp)
    sd      x24, 24*8(sp)
    sd      x25, 25*8(sp)
    sd      x26, 26*8(sp)
    sd      x27, 27*8(sp)
    sd      x28, 28*8(sp)
    sd      x29, 29*8(sp)
    sd      x30, 30*8(sp)
    sd      x31, 31*8(sp)

    # 保存 sstatus / sepc 到 TrapContext.sstatus / sepc
    csrr    t0, sstatus
    csrr    t1, sepc
    sd      t0, 32*8(sp)
    sd      t1, 33*8(sp)

    # 把“用户栈指针”从 sscratch 取出来，填到 x2 的槽里：
    csrr    t2, sscratch
    sd      t2, 2*8(sp)

    # load kernel_satp into t0
    ld t0, 34*8(sp)
    # load trap_handler into t1
    ld t1, 35*8(sp)
    # move to kernel_sp
    ld sp, 36*8(sp)
    # switch to kernel space
    csrw satp, t0
    sfence.vma
    # jump to trap_handler
    jr t1



    
__restore:
    # a0: *TrapContext in user space(Constant); a1: user space token

    csrw satp, a1
    sfence.vma
    csrw sscratch, a0
    mv sp, a0

    # now sp points to TrapContext in user space, start restoring based on it


    # 这里 sp = TrapContext*
    # 恢复 sstatus / sepc / 用户栈指针（到 sscratch）
    ld      t0, 32*8(sp)      # sstatus
    ld      t1, 33*8(sp)      # sepc
    ld      t2, 2*8(sp)       # x2 = 用户栈
    csrw    sstatus, t0
    csrw    sepc,    t1
    csrw    sscratch, t2      # 让 sscratch = 用户栈





    # 恢复通用寄存器（除了 x2，我们通过 sscratch 传递）
    ld      x0,  0*8(sp)
    ld      x1,  1*8(sp)
    # x2 通过 sscratch + csrrw 还原
    ld      x3,  3*8(sp)
    ld      x4,  4*8(sp)
    ld      x5,  5*8(sp)
    ld      x6,  6*8(sp)
    ld      x7,  7*8(sp)
    ld      x8,  8*8(sp)
    ld      x9,  9*8(sp)
    ld      x10, 10*8(sp)
    ld      x11, 11*8(sp)
    ld      x12, 12*8(sp)
    ld      x13, 13*8(sp)
    ld      x14, 14*8(sp)
    ld      x15, 15*8(sp)
    ld      x16, 16*8(sp)
    ld      x17, 17*8(sp)
    ld      x18, 18*8(sp)
    ld      x19, 19*8(sp)
    ld      x20, 20*8(sp)
    ld      x21, 21*8(sp)
    ld      x22, 22*8(sp)
    ld      x23, 23*8(sp)
    ld      x24, 24*8(sp)
    ld      x25, 25*8(sp)
    ld      x26, 26*8(sp)
    ld      x27, 27*8(sp)
    ld      x28, 28*8(sp)
    ld      x29, 29*8(sp)
    ld      x30, 30*8(sp)
    ld      x31, 31*8(sp)



    # 再次交换 sp / sscratch：
    #   现在：sp      = 内核栈
    #        sscratch= 用户栈
    #   交换后：sp      = 用户栈（即 x2）
    #          sscratch= 内核栈



    csrrw   sp, sscratch, sp

   

    sret
