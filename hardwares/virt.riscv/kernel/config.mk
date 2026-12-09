CPU = rv64
QEMU_FLAGS = -cpu $(CPU) -M virt -smp 1 -m 2G -bios default -display none -serial mon:stdio
QEMU_FLAGS += -device loader,file=../../../system/root.ext2,addr=0xe0000000
QEMU_FLAGS += -device virtio-gpu-device -device virtio-keyboard-device
ARCH_CFLAGS = -march=rv64g
ARCH=rv64

#----multi core(SMP)------
SMP=no

DEBUG=yes
