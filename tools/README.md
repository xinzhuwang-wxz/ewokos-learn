# Tools

- [`make_virt_dmg.sh`](make_virt_dmg.sh) packages the AArch64 virt kernel and rootfs into a macOS app and DMG. Its inputs and runtime configuration are documented in the [`porting.qemu` README](../porting.qemu/README.md).
- [`makesd.sh`](makesd.sh) is the physical SD-card setup entry point.
- [`projmenu.sh`](projmenu.sh) selects the architecture, machine and projects for a build.
- [`projsel.sh`](projsel.sh) provides the interactive project selector used by `projmenu.sh`.

## ext2/ext3 partition formatting

Format the partition with ext2/ext3 using one of these commands:

    sudo mke2fs -L rootfs -b 1024 -I 128 /dev/(SD_PARTITION_EXT4)
		or:
    sudo mke2fs -L rootfs -b 4096 -I 128 /dev/(SD_PARTITION_EXT4)
		or:
    sudo mke2fs -t ext3 -L rootfs -b 1024 -I 128 /dev/(SD_PARTITION_EXT4)
		or:
    sudo mke2fs -t ext3 -L rootfs -b 4096 -I 128 /dev/(SD_PARTITION_EXT4)
