     .section .text.entry      		# 定义了一个代码段，名为entry
     .globl _start					# 声明 _start 标签为全局符号，使其在链接过程中可见。
_start:
    la sp, boot_stack_top			# 加载 bst地址到栈指针sp
    call os_main					# 调用 os_main函数

    .section .bss.stack				# 定义了一个未初始化数据段.bss，用作栈空间
    .globl boot_stack_lower_bound	# 
boot_stack_lower_bound:				
    .space 4096 * 16				# 分别 4096 * 16 即 64kb空间作于栈空间
    .globl boot_stack_top			# 声明 boot_stack_top 标签为全局符号，使其在链接过程中可见。
boot_stack_top:						# 定义 boot_stack_top 标签，表示栈空间的结束地址。

