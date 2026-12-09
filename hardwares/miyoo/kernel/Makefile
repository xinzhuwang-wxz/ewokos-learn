include config.mk

LDS = mkos.lds.S

OS_IMG = kernel7.img
OS_ELF = kernel7.elf

ifeq ($(origin EWOKOS_ROOT_DIR),undefined)
EWOKOS_ROOT_DIR := $(if $(ewokos),$(ewokos),$(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../../..))
endif
ewokos = $(EWOKOS_ROOT_DIR)
ifneq ($(words $(EWOKOS_ROOT_DIR)),1)
$(error EWOKOS_ROOT_DIR must not contain whitespace: $(EWOKOS_ROOT_DIR))
endif

include make.bsp
include $(EWOKOS_ROOT_DIR)/kernel/platform/arm/make.rule
