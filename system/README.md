# Root filesystem and login

EwokOS uses machine-specific build recipes; there is no generic `system/Makefile`. Build the reference AArch64 QEMU root filesystem and kernel from the repository root:

```sh
make -C porting.qemu/system x
make -C porting.qemu/system sd
make -C porting.qemu/kernel
```

Use `make -C porting.qemu/system basic` for the base userland, or `network` / `gui` for those layers. Use `make -C porting.qemu/kernel run-headless` for a serial session, or `run` for the graphical console. The machine-specific recipes compose `system/basic`, `system/network`, `system/gui`, and `system/xwin`; hardware ports use their corresponding `hardwares/*/system` entries.

Default development accounts from `system/basic/etc/passwd`:

| User | Password |
|------|----------|
| `root` | `root` |
| `misa` | `misa` |
| `guest` | empty |

See the repository `README.md` for the complete build and login flow. These are development defaults, not credentials for a production deployment.
