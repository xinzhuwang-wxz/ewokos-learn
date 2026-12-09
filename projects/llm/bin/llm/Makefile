PROJS_ROOT_DIR=../../..
include $(PROJS_ROOT_DIR)/make.inc

BUILD_DIR = $(EWOKOS_SYS_DIR)/build_$(ARCH)/$(HW)
KUDA_DIR = $(PROJS_ROOT_DIR)/kuda
OPS_DIR = $(KUDA_DIR)/libs/kuda/ops

CFLAGS += -I $(BUILD_DIR)/include -I$(KUDA_DIR)/include -I$(OPS_DIR)
LDFLAGS += -L $(BUILD_DIR)/lib

TASK = llm
TASK_OBJS = $(ARCH)/$(TASK).o $(ARCH)/llm_server.o
ifeq ($(HW),virt)
TASK_OBJS += $(patsubst $(OPS_DIR)/%.cu,$(ARCH)/ops/%.o,$(wildcard $(OPS_DIR)/*.cu)) \
	$(patsubst $(OPS_DIR)/%.c,$(ARCH)/ops/%.o,$(wildcard $(OPS_DIR)/sim_*.c))
endif
TASK_DIR = $(BUILD_DIR)/rootfs/bin
KUDA_LIB = $(BUILD_DIR)/lib/libkuda.a
LLM_LIB = $(BUILD_DIR)/lib/libllm.a
TOK_LIB = $(BUILD_DIR)/lib/libllmtok.a
GGUF_LIB = $(BUILD_DIR)/lib/libllmgguf.a

ifeq ($(HW),orin.nano)
GPU_LIBS = -lga10br -lbsp
endif
ifeq ($(HW),8gen3)
GPU_LIBS = -lkudabsp -lg2dclient -u kuda_backend_bsp -u kuda_sim_module_ops
KUDA_BSP_LIB = $(BUILD_DIR)/lib/libkudabsp.a
endif

all: $(TASK)

# Always rebuild llm's own libs first: qwen/llama stage differently-named
# archives into the same shared tree, but libllm depends on libllmtok and
# libllmgguf being current.
.PHONY: llm_libs
llm_libs:
	$(MAKE) -C $(PROJS_ROOT_DIR)/llm/libs HW=$(HW) ARCH=$(ARCH)

ifeq ($(HW),8gen3)
$(KUDA_LIB):
	$(MAKE) -C $(EWOKOS_ROOT_DIR)/machines/qcom/8gen3/system/libs/kuda HW=$(HW) ARCH=$(ARCH)
else
$(KUDA_LIB):
	$(MAKE) -C $(KUDA_DIR)/libs/kuda HW=$(HW) ARCH=$(ARCH)
endif

$(TASK): $(TASK_OBJS) $(KUDA_LIB) $(KUDA_BSP_LIB) llm_libs $(SDK_DIR)/lib/libewoksys.a
	mkdir -p $(TASK_DIR)
	$(LD) -Ttext=100 $(TASK_OBJS) -u kuda_backend_bsp -u kuda_sim_module_ops --start-group $(GPU_LIBS) $(KUDA_LIB) $(LLM_LIB) $(TOK_LIB) $(GGUF_LIB) --end-group -o $(TASK_DIR)/$(TASK) $(LDFLAGS) -lsocket -ltinyjson -lopenlibm $(EWOK_LIBC)
ifeq ($(HW),virt)
	mkdir -p $(BUILD_DIR)/rootfs/lib/kuda $(BUILD_DIR)/rootfs/lib/llm
	cp $(KUDA_DIR)/cubin/ops.cubin $(BUILD_DIR)/rootfs/lib/kuda/
	cp $(PROJS_ROOT_DIR)/llm/models/edge202-llama-q4k-q6k.gguf $(BUILD_DIR)/rootfs/lib/llm/
	cp $(PROJS_ROOT_DIR)/llm/models/edge202-llama-q4k-q6k.gguf $(BUILD_DIR)/rootfs/m.gguf
endif

$(ARCH)/$(TASK).o: $(TASK).c
	@mkdir -p $(ARCH)
	$(CC) $(CFLAGS) -c $< -o $@

$(ARCH)/llm_server.o: ../llm_server/llm_server.c
	@mkdir -p $(ARCH)
	$(CC) $(CFLAGS) -c $< -o $@

$(ARCH)/ops/%.o: $(OPS_DIR)/%.cu
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DKUDA_SIM -x c -c $< -o $@

$(ARCH)/ops/%.o: $(OPS_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DKUDA_SIM -c $< -o $@

clean:
	rm -rf $(ALL_ARCH_DIRS)
	rm -f *.o

.PHONY: all clean