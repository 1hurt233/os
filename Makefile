# ========= 工具链 =========
CROSS_COMPILE ?= riscv64-unknown-elf-

CC      = $(CROSS_COMPILE)gcc
AS      = $(CROSS_COMPILE)gcc      # 用 gcc 当汇编器，方便带上 -march/-mabi
OBJCOPY = $(CROSS_COMPILE)objcopy
OBJDUMP = $(CROSS_COMPILE)objdump

# ========= 目录 =========
SRC_DIR = kernel
OUT_DIR = target

# ========= 编译 / 链接选项 =========
# 按你机器情况选合适指令集：rv64imac / rv64gc 等
ARCH  = -march=rv64imac -mabi=lp64
CFLAGS  = $(ARCH) -mcmodel=medany -nostdlib -ffreestanding -fno-builtin \
          -fno-pic -fno-stack-protector -Wall -O2
ASFLAGS = $(ARCH) -mcmodel=medany -nostdlib -ffreestanding
LDFLAGS = $(ARCH) -mcmodel=medany -nostdlib -ffreestanding -T $(SRC_DIR)/os.ld \
          -Wl,-nostdlib -Wl,-static -Wl,--no-relax

# ========= 源文件 =========
SRCS_ASM = \
	$(SRC_DIR)/entry.S \
	$(SRC_DIR)/trap_entry.S \
	$(SRC_DIR)/link_app.S \
	$(SRC_DIR)/switch.S

SRCS_C = \
    $(SRC_DIR)/sbi.c \
    $(SRC_DIR)/app.c \
    $(SRC_DIR)/syscall.c \
    $(SRC_DIR)/trap.c \
    $(SRC_DIR)/main.c \
    $(SRC_DIR)/task.c \
    $(SRC_DIR)/fs.c \
    $(SRC_DIR)/mem.c \
    $(SRC_DIR)/timer.c \
    $(SRC_DIR)/mmu.c


# 把 kernel/*.c, *.S 变成 target/*.o
OBJS = $(SRCS_ASM:$(SRC_DIR)/%.S=$(OUT_DIR)/%.o) \
       $(SRCS_C:$(SRC_DIR)/%.c=$(OUT_DIR)/%.o)

ELF = $(OUT_DIR)/os.elf
BIN = $(OUT_DIR)/os.bin

# ========= 默认目标 =========
all: $(BIN)

# 1) 先链接出 ELF
$(ELF): $(OBJS) $(SRC_DIR)/os.ld
	@mkdir -p $(OUT_DIR)
	$(CC) $(LDFLAGS) -o $@ $(OBJS)

# 2) 再从 ELF 导出 BIN
$(BIN): $(ELF)
	$(OBJCOPY) -O binary $< $@

# ========= 编译 C =========
$(OUT_DIR)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(OUT_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

# ========= 编译汇编 =========
$(OUT_DIR)/%.o: $(SRC_DIR)/%.S
	@mkdir -p $(OUT_DIR)
	$(AS) $(ASFLAGS) -c $< -o $@

# ========= 清理 =========
.PHONY: clean
clean:
	rm -rf $(OUT_DIR)/*.o $(OUT_DIR)/os.elf $(OUT_DIR)/os.bin


run:
	qemu-system-riscv64 -machine virt -nographic -bios opensbi.bin -device loader,file=target/os.bin,addr=0x80200000

debug:
	qemu-system-riscv64 \
  -machine virt \
  -nographic \
  -bios opensbi.bin \
  -kernel target/os.elf \
  -S -s