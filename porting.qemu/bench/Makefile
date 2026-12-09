SYS_DIR = ../../system
ARCH ?= aarch64
HW ?= virt
include $(SYS_DIR)/platform/$(ARCH)/make.rule

.DEFAULT_GOAL := all

BUILD_DIR = $(SYS_DIR)/build_$(ARCH)/$(HW)
OUT_DIR ?= build
LDFLAGS = -L $(BUILD_DIR)/lib
CFLAGS += -I $(BUILD_DIR)/include

TASK_OBJS = $(ARCH)/sysbench.o
LD_LIB_DEPS = \
	$(BUILD_DIR)/lib/libewoksys.a \
	$(BUILD_DIR)/lib/libc.a \
	$(BUILD_DIR)/lib/libgloss.a
TASK = $(OUT_DIR)/sysbench

all: $(TASK)

$(TASK): $(TASK_OBJS) $(LD_LIB_DEPS)
	$(LD) -Ttext=100 $(TASK_OBJS) -o $(TASK) $(LDFLAGS) $(EWOK_LIBC)

clean:
	rm -f $(TASK_OBJS) $(TASK)

.PHONY: all clean
