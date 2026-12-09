include config.mk

LDS_QEMU = mkos.lds.qemu.S
LDS = mkos.lds.S

OS_IMG = kernel7.img
OS_ELF = kernel7.elf
OS_QEMU_IMG = kernel7.qemu.img
OS_QEMU_ELF = kernel7.qemu.elf

QEMU_CMD = qemu-system-aarch64

ifeq ($(origin EWOKOS_ROOT_DIR),undefined)
EWOKOS_ROOT_DIR := $(if $(ewokos),$(ewokos),$(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../../..))
endif
ewokos = $(EWOKOS_ROOT_DIR)
ifneq ($(words $(EWOKOS_ROOT_DIR)),1)
$(error EWOKOS_ROOT_DIR must not contain whitespace: $(EWOKOS_ROOT_DIR))
endif

include make.bsp
include $(EWOKOS_ROOT_DIR)/kernel/platform/arm/make.rule
