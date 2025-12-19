# ========= 工具链 =========
# autotest-for-oskernel 会在项目根目录执行 `make all` 进行编译。
# 建议输出 `kernel-rv`（以及可选的 `kernel-la`）。
#
# CROSS_COMPILE 可由外部覆盖；未设置时自动探测可用工具链前缀。
ifeq ($(origin CROSS_COMPILE), undefined)
CROSS_COMPILE := $(shell \
	if command -v riscv64-unknown-elf-gcc >/dev/null 2>&1; then echo riscv64-unknown-elf-; \
	elif command -v riscv64-linux-musl-gcc >/dev/null 2>&1; then echo riscv64-linux-musl-; \
	elif command -v riscv64-linux-gnu-gcc >/dev/null 2>&1; then echo riscv64-linux-gnu-; \
	else echo riscv64-unknown-elf-; fi)
endif

CC      = $(CROSS_COMPILE)gcc
AS      = $(CROSS_COMPILE)gcc      # 用 gcc 当汇编器，方便带上 -march/-mabi
LD      = $(CROSS_COMPILE)ld
OBJCOPY = $(CROSS_COMPILE)objcopy
OBJDUMP = $(CROSS_COMPILE)objdump

# ========= 目录 =========
SRC_DIR = kernel
OUT_DIR = target

# ========= 编译 / 链接选项 =========
# 按你机器情况选合适指令集：rv64imac / rv64gc 等
ARCH  = -march=rv64imac -mabi=lp64
CFLAGS  = $(ARCH) -mcmodel=medany -nostdlib -ffreestanding -fno-builtin \
          -fno-pic -fno-stack-protector -Wall -O2 -MMD -MP
ASFLAGS = $(ARCH) -mcmodel=medany -nostdlib -ffreestanding -MMD -MP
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
    $(SRC_DIR)/mmu.c \
    $(SRC_DIR)/virtio_blk.c \
    $(SRC_DIR)/printf.c \
    $(SRC_DIR)/efs.c


# ========= LWEXT4 =========
LWEXT4_DIR := third_party/lwext4

LWEXT4_SRCS := $(wildcard $(LWEXT4_DIR)/src/*.c)
LWEXT4_OBJS := $(LWEXT4_SRCS:%.c=$(OUT_DIR)/%.o)

CFLAGS += -I$(LWEXT4_DIR)/include -I$(SRC_DIR) -DLWEXT4_NO_STDIO \
          -DCONFIG_USE_DEFAULT_CFG=1 \
          -DCONFIG_HAVE_OWN_ERRNO=1 \
          -DCONFIG_DEBUG_PRINTF=0 \
          -DCONFIG_DEBUG_ASSERT=0 \
          -DCONFIG_USE_USER_MALLOC=1


# 把 kernel/*.c, *.S 变成 target/*.o
OBJS = $(SRCS_ASM:$(SRC_DIR)/%.S=$(OUT_DIR)/%.o) \
       $(SRCS_C:$(SRC_DIR)/%.c=$(OUT_DIR)/%.o) \
       $(LWEXT4_OBJS)

# ========= Musl preload (fix sbrk/brk) =========
PRELOAD_SRC := preload/sbrkfix.c
PRELOAD_B64 := preload/hurtos_sbrkfix.so.b64
PRELOAD_SO  := $(OUT_DIR)/hurtos_sbrkfix.so
PRELOAD_OBJ := $(OUT_DIR)/hurtos_sbrkfix_blob.o

OBJS += $(PRELOAD_OBJ)

$(PRELOAD_SO): $(PRELOAD_B64)
	@mkdir -p $(OUT_DIR)
	base64 -d $< > $@

$(PRELOAD_OBJ): $(PRELOAD_SO)
	$(LD) -r -b binary -o $@ $<

ELF = $(OUT_DIR)/os.elf
BIN = $(OUT_DIR)/os.bin

KERNEL_RV := kernel-rv
KERNEL_LA := kernel-la

# ========= 默认目标（比赛评测入口）=========
.PHONY: all
all: $(KERNEL_RV) $(KERNEL_LA)

.PHONY: user
user:
	$(MAKE) -C user all CROSS_COMPILE=$(CROSS_COMPILE)

# link_app.S 里 incbin 依赖 user/target/*.elf，先构建用户程序
$(OUT_DIR)/link_app.o: user

$(KERNEL_RV): $(BIN)
	cp $< $@

# 说明：当前仓库只实现了 RISC-V 版本。为了兼容评测脚本可能尝试启动 `kernel-la`，
# 这里生成一个占位文件（非 LoongArch 可执行内核，无法通过 la 测试）。
$(KERNEL_LA): $(ELF)
	@echo "[WARN] kernel-la is a placeholder (LoongArch not implemented)"
	cp $< $@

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

$(OUT_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# ========= 编译汇编 =========
$(OUT_DIR)/%.o: $(SRC_DIR)/%.S
	@mkdir -p $(OUT_DIR)
	$(AS) $(ASFLAGS) -c $< -o $@

# ========= 清理 =========
.PHONY: clean
clean:
	rm -rf $(OUT_DIR) $(KERNEL_RV) $(KERNEL_LA)


run:
	qemu-system-riscv64 -machine virt -nographic -bios opensbi.bin -device loader,file=target/os.bin,addr=0x80200000

SDCARD_IMG := ./img/sdcard-rv.img
$(SDCARD_IMG):
	wget https://github.com/oscomp/testsuits-for-oskernel/releases/download/pre-20250615/sdcard-rv.img.xz
	unxz sdcard-rv.img.xz

run-ext4: $(BIN) $(SDCARD_IMG)
	qemu-system-riscv64 \
		-machine virt \
		-kernel $(BIN) \
		-m 512M \
		-nographic \
		-smp 1 \
		-bios opensbi.bin \
		-global virtio-mmio.force-legacy=true \
		-drive file=$(SDCARD_IMG),if=none,format=raw,id=x0 \
		-device virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0 \
		-no-reboot

debug:
	qemu-system-riscv64 \
  -machine virt \
  -nographic \
  -bios opensbi.bin \
  -kernel target/os.elf \
  -S -s

# Auto header dependencies
DEPS := $(OBJS:.o=.d)
-include $(DEPS)
