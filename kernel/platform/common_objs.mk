# default to parallel build; sub-makes share the jobserver via $(MAKE)
ifeq ($(MAKELEVEL),0)
ifeq ($(filter -j%,$(MAKEFLAGS)),)
NPROCS := $(shell sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 4)
MAKEFLAGS += -j$(NPROCS)
endif
endif

# ---------------------------------------------------------------------------
# Per-machine, per-configuration object isolation.
#
# Every machine (machines/<name>/kernel, porting.qemu/kernel, ...) compiles the
# SAME shared kernel/ sources with its own codegen flags. make tracks only
# source timestamps, never those flags, so objects from different machines or
# configurations must not share a directory. The kernel Makefile always lives
# at <machine>/kernel, hence the default machine name is CURDIR's parent.
#
# The configuration fingerprint covers the inputs consumed by the platform
# make.rules when they derive CFLAGS/ASFLAGS. ccache can still de-duplicate
# identical compiles across machines and configurations. Objects from older
# revisions without a fingerprint are deliberately neither reused nor removed.
#
# A platform make.rule may still set KERNEL_OBJ_DIR explicitly to opt out of
# the default object key. The link config stamp also makes returning to an
# older object cache relink the shared ELF/IMG instead of leaving the image
# from the most recently built configuration.
# ---------------------------------------------------------------------------
MACHINE ?= $(notdir $(abspath $(CURDIR)/..))
ifeq ($(strip $(MACHINE)),)
MACHINE := default
endif
KERNEL_CONFIG_SHA256 := $(shell command -v sha256sum 2>/dev/null || command -v shasum 2>/dev/null)
ifeq ($(strip $(KERNEL_CONFIG_SHA256)),)
$(error KERNEL_OBJ_DIR requires sha256sum or shasum)
endif
KERNEL_CONFIG_INPUT = ARCH=$(ARCH);ARCH_VER=$(ARCH_VER);MACHINE=$(MACHINE);SMP=$(SMP);PAGE_SIZE=$(PAGE_SIZE);DEBUG=$(DEBUG);ARCH_CFLAGS=$(ARCH_CFLAGS);ARCH_LD_FLAGS=$(ARCH_LD_FLAGS)
KERNEL_CONFIG_FINGERPRINT := $(firstword $(shell printf '%s\n' '$(subst ','\'',$(KERNEL_CONFIG_INPUT))' | $(KERNEL_CONFIG_SHA256)))
ifndef KERNEL_OBJ_DIR
KERNEL_OBJ_DIR := $(ARCH)/$(MACHINE)/$(KERNEL_CONFIG_FINGERPRINT)
endif

KERNEL_CONFIG_STAMP = $(BUILD_DIR)/.kernel-config-$(MACHINE)
.PHONY: KERNEL_CONFIG_FORCE
KERNEL_CONFIG_FORCE:
$(KERNEL_CONFIG_STAMP): KERNEL_CONFIG_FORCE
	@if ! printf '%s\n' '$(subst ','\'',$(KERNEL_CONFIG_INPUT))' | cmp -s - $@ 2>/dev/null; then \
		printf '%s\n' '$(subst ','\'',$(KERNEL_CONFIG_INPUT))' > $@; \
	fi

KERNEL_TO_ARCH_OBJ = $(if $(filter ./,$(dir $(1))),$(KERNEL_OBJ_DIR)/$(notdir $(1)),$(dir $(1))$(KERNEL_OBJ_DIR)/$(notdir $(1)))
KERNEL_TO_ARCH_OBJS = $(foreach obj,$(1),$(call KERNEL_TO_ARCH_OBJ,$(obj)))

define KERNEL_OBJ_RULE_C
$(call KERNEL_TO_ARCH_OBJ,$(1)): $(basename $(1)).c
	@mkdir -p $$(dir $$@)
	$$(CC) $$(CFLAGS) -MMD -MP -c $$< -o $$@
endef

define KERNEL_OBJ_RULE_CC
$(call KERNEL_TO_ARCH_OBJ,$(1)): $(basename $(1)).cc
	@mkdir -p $$(dir $$@)
	$$(CXX) $$(CXXFLAGS) -MMD -MP -c $$< -o $$@
endef

define KERNEL_OBJ_RULE_CPP
$(call KERNEL_TO_ARCH_OBJ,$(1)): $(basename $(1)).cpp
	@mkdir -p $$(dir $$@)
	$$(CXX) $$(CXXFLAGS) -MMD -MP -c $$< -o $$@
endef

define KERNEL_OBJ_RULE_S
$(call KERNEL_TO_ARCH_OBJ,$(1)): $(basename $(1)).S
	@mkdir -p $$(dir $$@)
	$$(CC) $$(CFLAGS) -MMD -MP -c $$< -o $$@
endef

define KERNEL_OBJ_RULE_s
$(call KERNEL_TO_ARCH_OBJ,$(1)): $(basename $(1)).s
	@mkdir -p $$(dir $$@)
	$$(AS) $$(ASFLAGS) -o $$@ $$<
endef

define KERNEL_EMIT_OBJ_RULES
$(foreach obj,$(sort $(KERNEL_ALL_RAW_OBJS)),\
$(if $(wildcard $(basename $(obj)).c),$(eval $(call KERNEL_OBJ_RULE_C,$(obj))),)\
$(if $(wildcard $(basename $(obj)).cc),$(eval $(call KERNEL_OBJ_RULE_CC,$(obj))),)\
$(if $(wildcard $(basename $(obj)).cpp),$(eval $(call KERNEL_OBJ_RULE_CPP,$(obj))),)\
$(if $(wildcard $(basename $(obj)).S),$(eval $(call KERNEL_OBJ_RULE_S,$(obj))),)\
$(if $(wildcard $(basename $(obj)).s),$(eval $(call KERNEL_OBJ_RULE_s,$(obj))),))
endef
