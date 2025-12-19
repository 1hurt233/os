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
          -Wall -O2 -I$(SRC_DIR) -MMD -MP

ASFLAGS = $(ARCH) -mcmodel=medany -nostdlib -ffreestanding -MMD -MP

# --------- COMMON 源文件（所有 app 都会链接这些） ---------
COMMON_C = \
	$(SRC_DIR)/syscall.c \
	$(SRC_DIR)/userlib.c

COMMON_S = \
	$(SRC_DIR)/entry.S

COMMON_OBJS = \
	$(COMMON_C:$(SRC_DIR)/%.c=$(OUT_DIR)/%.o) \
	$(COMMON_S:$(SRC_DIR)/%.S=$(OUT_DIR)/%.o)

# --------- 查找所有 appX.c ---------
APP_SRCS  = $(wildcard $(SRC_DIR)/app*.c $(SRC_DIR)/ch5b_*.c)
APP_NAMES = $(notdir $(APP_SRCS:.c=))        # app0 app1 app2 ...
APP_ELFS  = $(APP_NAMES:%=$(OUT_DIR)/%.elf)
APP_BINS  = $(APP_NAMES:%=$(OUT_DIR)/%.bin)
APP_OBJS  = $(APP_NAMES:%=$(OUT_DIR)/%.o)

# 默认：生成所有 appX.bin
all: $(APP_BINS) $(APP_ELFS)

# --------- 每个 appX.elf：由 appX.o + 公共对象链接 ---------
$(OUT_DIR)/%.elf: $(OUT_DIR)/%.o $(COMMON_OBJS)
	@mkdir -p $(OUT_DIR)
	$(CC) $(CFLAGS) -nostdlib -static \
		-T $(SRC_DIR)/linker.ld \
		-o $@ $(OUT_DIR)/$*.o $(COMMON_OBJS)

# --------- appX.elf → appX.bin ---------
$(OUT_DIR)/%.bin: $(OUT_DIR)/%.elf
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

# Auto header dependencies
DEPS := $(COMMON_OBJS:.o=.d) $(APP_OBJS:.o=.d)
-include $(DEPS)
