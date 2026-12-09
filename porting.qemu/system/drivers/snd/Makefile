SYS_DIR=../../../../system
include $(SYS_DIR)/platform/$(ARCH)/make.rule

BUILD_DIR = $(SYS_DIR)/build_$(ARCH)/$(HW)
TARGET_DIR = $(BUILD_DIR)/rootfs

LDFLAGS = -L $(BUILD_DIR)/lib

CFLAGS += -I $(BUILD_DIR)/include

SND_OBJS = $(ARCH)/snd.o
SNDTEST_OBJS = $(ARCH)/sndtest.o

SND = $(TARGET_DIR)/drivers/virt/snd
SNDTEST = $(TARGET_DIR)/bin/sndtest

$(SND): $(SND_OBJS) \
		$(BUILD_DIR)/lib/libewoksys.a \
		$(BUILD_DIR)/lib/libarch_virt.a \
		$(BUILD_DIR)/lib/libbsp.a
	$(LD) -Ttext=100 $(SND_OBJS) -o $(SND) $(LDFLAGS) $(BSP_LFLAGS) $(EWOK_LIBC)

sndtest: $(SNDTEST)

$(SNDTEST): $(SNDTEST_OBJS) \
		$(BUILD_DIR)/lib/libewoksys.a \
		$(BUILD_DIR)/lib/libarch_virt.a \
		$(BUILD_DIR)/lib/libbsp.a
	$(LD) -Ttext=100 $(SNDTEST_OBJS) -o $(SNDTEST) $(LDFLAGS) $(BSP_LFLAGS) $(EWOK_LIBC)

clean:
	rm -f $(SND_OBJS) $(SNDTEST_OBJS)

.PHONY: sndtest
