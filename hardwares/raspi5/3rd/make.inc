ifeq ($(ARCH),)
export ARCH=aarch64
endif
export ARCH_VER=v8

MAKEINC_DIR := $(dir $(lastword $(MAKEFILE_LIST)))
ifeq ($(origin EWOKOS_ROOT_DIR),undefined)
EWOKOS_ROOT_DIR := $(if $(ewokos),$(ewokos),$(abspath $(MAKEINC_DIR)/../../..))
endif
ewokos = $(EWOKOS_ROOT_DIR)
ifneq ($(words $(EWOKOS_ROOT_DIR)),1)
$(error EWOKOS_ROOT_DIR must not contain whitespace: $(EWOKOS_ROOT_DIR))
endif

export BSP_LFLAGS= -lbsp -larch_bcm2712

ifeq ($(HW),)
export HW=raspi5
endif

SYS_ROOT_DIR = $(EWOKOS_ROOT_DIR)/system
SYS_BUILD_DIR = $(SYS_ROOT_DIR)/build


include $(SYS_ROOT_DIR)/platform/$(ARCH)/make.rule

SDK_DIR= $(SYS_ROOT_DIR)/build_$(ARCH)/$(HW)
LDFLAGS += -L $(SDK_DIR)/lib
CFLAGS += -I include -I $(SDK_DIR)/include
CXXFLAGS += -I include -I $(SDK_DIR)/include
