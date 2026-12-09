# EwokOS

> **English** | [中文](README.zh.md)

EwokOS is a lightweight microkernel operating system for edge computing and hands-on OS learning. It is not a Linux derivative: the kernel, user-space services, window system, and native `libewoksys` are implemented by the project, with portable third-party libraries integrated alongside them.

This repository is a cleaned, self-contained **plain source tree**. Both `hardwares/` and `projects/` are included directly, so no submodules, internal workspaces, or extra source bundles are required.

## Contents

- [Highlights](#highlights)
- [Quick start](#quick-start)
- [Reproducible checks](#reproducible-checks)
- [Measured results](#measured-results)
- [Source layout](#source-layout)
- [Architecture](#architecture)
- [Platform boundaries](#platform-boundaries)
- [Security and distribution](#security-and-distribution)
- [Documentation and license](#documentation-and-license)

## Highlights

- **Microkernel plus composable user services**: scheduling, memory, interrupts, IPC, signals, and syscalls stay in the kernel; filesystems, networking, display, and most drivers run as user services.
- **A complete system stack**: shell, VFS, ext2/ext3, an X-like desktop, networking, and ports for QEMU, x86, ARM, AArch64, and RISC-V.
- **Edge-AI paths**: KUDA provides a CUDA-driver-API-compatible compute layer, while OpenCL, Vulkan, GLES2/EGL, and CPU fallbacks support heterogeneous targets.
- **Real verification**: build and boot AArch64 images, run deterministic inference, reject invalid input, and recover in QEMU instead of merely presenting static code.
- **Readable machine-centric builds**: each port exposes its own kernel, drivers, rootfs, and deployment recipes for incremental learning and experimentation.

## Quick start

### Requirements

For the AArch64 example:

- A POSIX build environment, `make`, and Python 3
- `aarch64-none-elf-gcc`
- `qemu-system-aarch64`
- `e2cp` and `e2fsck` (usually from e2tools/e2fsprogs)

Other machine ports use different cross toolchains; consult each target's `README` and `Makefile`.

### Clone

```sh
git clone https://github.com/xinzhuwang-wxz/ewokos-learn.git
cd ewokos-learn
```

No `git submodule update` is needed.

### Build and boot AArch64 virt

```sh
make -C porting.qemu/system x
make -C porting.qemu/system sd
make -C porting.qemu/kernel PAGE_SIZE=64k
make -C porting.qemu/kernel run-headless PAGE_SIZE=64k
```

`x` builds the userland, `sd` creates the ext3 root filesystem, and `kernel` builds the kernel. For terminal and GUI alternatives, see `porting.qemu/README.md`.

Inside the guest:

```sh
ls /
cat /etc/passwd
echo EWOK_OK
```

## Reproducible checks

### Edge inference and recovery

A fixed tiny GGUF, operator cubin, and expected token sequence are included; no large model download is needed. After building, run:

```sh
python3 tools/edge/run_edge202_guest.py \
  --source-dir "$PWD" \
  --image "$PWD/porting.qemu/system/root_aarch64.img" \
  --output-dir /tmp/ewokos-edge-check
```

The guest performs one cold boot and checks:

1. The fixed input produces `ids: 177 106 177`.
2. Malformed and out-of-range tokens are rejected explicitly.
3. An invalid model returns a clear error.
4. Valid inference succeeds again afterwards.
5. Logout completes and QEMU exits with status 0.

Use a nonexistent output directory so stale results cannot mask a failure. For exported archives, the runner can read `.edge-source-revisions.txt` instead of requiring a `.git` directory.

### Additional entry points

- `tools/edge/run_qwen_cpu_perf.sh`: fixed-model, fixed-input, pinned-CPU A/A and A/B Qwen measurements.
- `hardwares/x86/kernel/scripts/matrix_run.sh`: x86 BIOS/UEFI and IDE/AHCI boot matrix.

Other performance entry points can be reproduced from the corresponding machine and tool directories. No research-process output is bundled; the published repository contains source and necessary test assets only.

## Measured results

The following comparisons use the same carrier and configuration. Original A values are reused as published baselines; current B was rebuilt and measured. They are not claims of universal gains across other hardware.

| Dimension | Original A | Current B | Result |
|---|---:|---:|---|
| virtfs verified 1 MiB reads | 7.691376 MiB/s | 14.604884 MiB/s | **+89.886%**, above the 2.106618 MiB/s noise band |
| Qwen3-4B Q4_K_M, Linux x86_64 CPU | 0.147472 tok/s | 0.160300 tok/s | **+8.699%**; decode time **−8.002%** |
| macgl CPU fragment, macOS arm64 | 326.338 ms | 247.372 ms | **−78.966 ms (24.198%)**, above the 75.324 ms noise band |

Correctness guards also passed: per-block virtfs checks; Qwen output IDs, load/prefill/RSS and HTTP 400 recovery; macgl pair direction, paired benefit, RSS, and pixel comparisons.

Additional delivery results:

- AHCI/NVMe mount, read/write, sync, remount, removal errors, reinsert, and cold-boot readback; all seven x86 HDD boot cases pass.
- Unused `kmalloc_vm/kfree_vm` code is removed, and those legacy symbols are absent from the current x86 kernel symbol table.
- The SDL alpha signed-shift UB is fixed, with byte-identical RGBA output in all four checked cases.

Physical-board, CUDA/TensorRT, and GPU-lookup results remain historical references rather than new measurements in this delivery.

## Source layout

```text
├── kernel/             # Kernel core, architectures, early loading, and kernel libraries
├── system/             # Base userland, GUI, networking, X, and platform build rules
├── hardwares/          # Machine kernels, BSPs, drivers, images, and deployment recipes
├── projects/           # KUDA, LLM, OpenCL, OpenGL, Vulkan, applications, and media
├── porting.qemu/       # Recommended AArch64/ARM QEMU build and boot flow
├── tools/              # Build, image, and verification tools
└── docs/               # Architecture, project conventions, and wiki documentation
```

Useful entry points:

- `kernel/kernel/src/`: scheduler, processes, IPC, MMU, IRQ, and syscalls.
- `system/basic/sys/`: `init`, `core`, `vfsd`, and filesystem services.
- `hardwares/*/kernel/`: machine boot and BSP code.
- `hardwares/*/system/`: drivers, user services, init, and rootfs recipes.
- `projects/llm/`: inference engine, model tools, and host/guest tests.
- `projects/kuda/`: compute backends and CPU simulation.

## Architecture

The system is layered as follows:

1. **Kernel and architecture**: memory, scheduling, interrupts, IPC, signals, SMP, and syscalls.
2. **Core services**: `init`, `core`, `vfsd`, storage, and device services.
3. **Machine ports**: BSPs, drivers, boot media, consoles, and deployment scripts.
4. **General userland**: shell, C library, networking, display, window system, and desktop applications.
5. **Compute and applications**: KUDA, LLM, OpenCL, OpenGL, Vulkan, and other `projects` applications.

Drivers and services are ordinary user processes and can be replaced by a new implementation after the old owner exits. This keeps the kernel small and makes independent driver recovery practical.

## Platform boundaries

The source covers:

- ARM, AArch64, RISC-V, and x86/x86_64;
- QEMU, Raspberry Pi families, Qualcomm 8gen3, Jetson Orin Nano, x86, and embedded targets;
- ext2/ext3, VFS, display, input, networking, and dynamic loading.

Validation depth differs by target. This delivery directly rechecked:

- AArch64 QEMU startup and inference recovery;
- x86 AHCI/NVMe and boot matrices;
- Qwen CPU inference on a Linux host;
- CPU graphics on macOS arm64.

No physical-board result is claimed without board evidence. Historical hardware numbers belong to their original documents and are not mixed with this round's QEMU/host measurements.

## Security and distribution

- Real Wi-Fi settings, SSH host keys, fixed private keys, and user credentials are not committed.
- WLAN uses `network.json.example` / `wifi.network.json.example`; real configuration is generated locally and ignored.
- SSH host keys are generated on first boot or injected locally; injected key files never belong in the source repository.
- Only fonts and test assets with clear redistribution permission are kept. Optional wolfSSL test directories containing embedded fixed test keys are excluded from this publication.
- Third-party licenses and provenance notices are preserved. EwokOS is not a Linux distribution or a derivative of another OS.

## Documentation and license

- `docs/02-project.md`: build, validation, and performance-measurement conventions.
- `docs/wiki/`: architecture, startup, drivers, GPU, and platform topics.
- `AGENTS.md`: source-maintenance and verification conventions.
- `LICENSE`: project license; third-party directories retain their own license files.

Original author: Misa.Z <misa.zhu@gmail.com>

Read, modify, and validate the build, driver, user-service, and edge-compute paths that interest you.
