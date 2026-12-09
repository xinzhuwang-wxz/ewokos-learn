PROJS_ROOT_DIR = ../../..
include $(PROJS_ROOT_DIR)/make.inc

BUILD_DIR = $(EWOKOS_SYS_DIR)/build_$(ARCH)/$(HW)
KUDA_DIR = $(PROJS_ROOT_DIR)/kuda
OPS_DIR = $(KUDA_DIR)/libs/kuda/ops

CFLAGS += -I$(BUILD_DIR)/include -I$(OPS_DIR)
LDFLAGS += -L$(BUILD_DIR)/lib

TASK = vectorAdd
TASK_DIR = $(BUILD_DIR)/rootfs/bin
KUDA_LIB = $(BUILD_DIR)/lib/libkuda.a
OPS_OBJS = $(patsubst $(OPS_DIR)/%.cu,$(ARCH)/ops/%.o,$(wildcard $(OPS_DIR)/*.cu)) \
	$(patsubst $(OPS_DIR)/%.c,$(ARCH)/ops/%.o,$(wildcard $(OPS_DIR)/sim_*.c))
TASK_OBJS = $(ARCH)/vectorAdd.o $(OPS_OBJS)

all: $(TASK)

$(KUDA_LIB):
	$(MAKE) -C $(KUDA_DIR)/libs/kuda ARCH=$(ARCH) HW=$(HW)

$(TASK): $(TASK_OBJS) $(KUDA_LIB) $(SDK_DIR)/lib/libewoksys.a $(SDK_DIR)/lib/libopenlibm.a
	mkdir -p $(TASK_DIR) $(BUILD_DIR)/rootfs/lib/kuda
	$(LD) -Ttext=100 $(TASK_OBJS) -u kuda_sim_module_ops $(KUDA_LIB) \
		-o $(TASK_DIR)/$(TASK) $(LDFLAGS) -lopenlibm $(EWOK_LIBC)
	cp $(KUDA_DIR)/cubin/vectorAdd.sm_87.cubin $(KUDA_DIR)/cubin/vectorAdd.fatbin \
		$(BUILD_DIR)/rootfs/lib/kuda/

$(ARCH)/vectorAdd.o: vectorAdd.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(ARCH)/ops/%.o: $(OPS_DIR)/%.cu
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DKUDA_SIM -x c -c $< -o $@

$(ARCH)/ops/%.o: $(OPS_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DKUDA_SIM -c $< -o $@

clean:
	rm -rf $(ALL_ARCH_DIRS)
	rm -f $(TASK_DIR)/$(TASK)

.PHONY: all clean
