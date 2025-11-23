# --------- 工具链配置 ---------
CROSS_COMPILE ?= riscv64-unknown-elf-
CC      = $(CROSS_COMPILE)gcc
OBJCOPY = $(CROSS_COMPILE)objcopy

# --------- 目录 ---------
SRC_DIR = code
OUT_DIR = target

# --------- 架构配置 ---------
ARCH    = -march=rv64imac -mabi=lp64

# --------- 编译选项 ---------
CFLAGS  = $(ARCH) -mcmodel=medany \
          -nostdlib -ffreestanding -fno-builtin \
          -fno-pic -fno-stack-protector \
          -Wall -O2 -I$(SRC_DIR)

ASFLAGS = $(ARCH) -mcmodel=medany -nostdlib -ffreestanding

# --------- 源文件 ---------
SRCS_C  = \
	$(SRC_DIR)/clear_bss.c \
	$(SRC_DIR)/syscall.c \
	$(SRC_DIR)/userlib.c \
	$(SRC_DIR)/hello.c

SRCS_S  = \
	$(SRC_DIR)/entry.S

# 把 code/*.c / *.S 变成 target/*.o
OBJS = $(SRCS_C:$(SRC_DIR)/%.c=$(OUT_DIR)/%.o) \
       $(SRCS_S:$(SRC_DIR)/%.S=$(OUT_DIR)/%.o)

# 最终输出文件名
ELF = $(OUT_DIR)/app.elf
BIN = $(OUT_DIR)/app.bin

# 默认目标：生成 bin
all: $(BIN)

# --------- 链接 ELF ---------
$(ELF): $(OBJS) $(SRC_DIR)/linker.ld
	@mkdir -p $(OUT_DIR)
	$(CC) $(CFLAGS) -Wl,-nostdlib -Wl,-static -T $(SRC_DIR)/linker.ld -o $@ $(OBJS)

# --------- ELF 转 bin ---------
$(BIN): $(ELF)
	$(OBJCOPY) -O binary $< $@

# --------- 编译 C ---------
$(OUT_DIR)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(OUT_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

# --------- 编译汇编 ---------
$(OUT_DIR)/%.o: $(SRC_DIR)/%.S
	@mkdir -p $(OUT_DIR)
	$(CC) $(ASFLAGS) -c $< -o $@

# --------- 清理 ---------
.PHONY: clean
clean:
	rm -rf $(OUT_DIR)
