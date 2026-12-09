.About
    -qemu virt porting

AArch64 kernel granule:
    The default 16 KiB kernel is for HVF (`QEMU_RUN_ACCEL=hvf QEMU_RUN_CPU=host`).
    QEMU's cortex-a72 model does not advertise 16 KiB translation-granule support;
    use a clean 64 KiB kernel build for TCG instead:
    ```
    make -C porting.qemu/kernel clean
    make -C porting.qemu/kernel PAGE_SIZE=64k
    make -C porting.qemu/kernel run-headless \
        QEMU_RUN_ACCEL=tcg QEMU_RUN_CPU=cortex-a72 PAGE_SIZE=64k
    ```
    Always clean and rebuild when switching granule. The root filesystem and the
    public userspace ABI are shared by both configurations.

AArch64 virt reference DT:
    `vm.dts` is generated from QEMU 6.2.0 (Debian 1:6.2+dfsg-2ubuntu6.32), with volatile seeds omitted. The runtime address ABI is unchanged.
    `make -C porting.qemu/kernel dts` requires `qemu-system-aarch64`, `dtc` and `python3`. It dumps a real DTB, decompiles it under `porting.qemu/kernel/build/dt/`, and checks CPU, GIC, RAM, UART and virtio semantics against the reference. The reference uses cortex-a72, GICv3, 4 CPUs and 8192 MiB. Changed memory/GIC settings intentionally fail against that reference instead of silently rewriting it. ARM32 is not accepted by this target.