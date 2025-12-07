OUTPUT_ARCH(riscv)
ENTRY(_start)

MEMORY
{ 
	ram (rxai!w) : ORIGIN = 0x80200000, LENGTH = 128M 
}
SECTIONS
{
	.text : {
        *(.text.entry)  /* 启动入口 */

        . = ALIGN(0x1000);
        strampoline = .;
        *(.text.trampoline)   /* 这里装 __alltraps/__restore */

        . = ALIGN(0x1000);
        *(.text .text.*)
    }

	.rodata : {
		*(.rodata .rodata.*)   
	} >ram

	.data : {
		. = ALIGN(4096);		
		*(.sdata .sdata.*)		
		*(.data .data.*)		
		PROVIDE(_data_end = .);	
	} >ram

	.bss :{
		*(.sbss .sbss.*)
		*(.bss .bss.*)
		*(COMMON)				
	} >ram

	/* 内核镜像结束地址 */
    PROVIDE(_ekernel = .);

}
