# ewokos-learn

> **English** | [中文](README.zh.md)

**[Online Source Reading (中文): ewokos-learn from boot to edge inference](https://xinzhuwang-wxz.github.io/ewokos-learn/reading/)**

**A learning-oriented EwokOS source tree with reproducible builds, measured optimizations, and observable failure recovery.**

This repository is based on **[MisaZhu/ewokos](https://github.com/MisaZhu/ewokos)**, created by **Misa.Z**. It is an independently maintained learning snapshot, not an upstream mirror or a replacement for the original project. For upstream development and the author's latest work, follow [the upstream EwokOS repository](https://github.com/MisaZhu/ewokos).

## Why this repository exists

`ewokos-learn` turns an engineering optimization round into a source tree that can be read, built, and checked by someone else:

- **One complete checkout**: `hardwares/` and `projects/` are ordinary directories, not submodules. No internal worktree or separate source bundle is needed.
- **Changes you can exercise**: storage hotplug and remount recovery, service restart, deterministic guest inference, and targeted performance work are exposed through real entry points.
- **Numbers with boundaries**: measured A/B results include the carrier, correctness guards, and unmeasured cases instead of a universal performance claim.
- **Source instead of process artifacts**: internal tickets, credentials, build images, cloud files, and bulky research evidence are not published.

The microkernel architecture and broad platform support come from upstream EwokOS. This repository's focus is the additional cleanup, optimization, recovery, and learning path described below.

## Start with a verified loop

### Requirements

For the AArch64 QEMU example, install:

- `make`, Python 3, and a POSIX build environment
- `aarch64-none-elf-gcc`
- `qemu-system-aarch64`
- `e2cp` and `e2fsck`, usually from e2tools/e2fsprogs

Other machine ports have their own toolchains and recipes.

### Build and boot

```sh
git clone https://github.com/xinzhuwang-wxz/ewokos-learn.git
cd ewokos-learn

make -C porting.qemu/system x
make -C porting.qemu/system sd
make -C porting.qemu/kernel PAGE_SIZE=64k
make -C porting.qemu/kernel run-headless PAGE_SIZE=64k
```

No `git submodule update` is needed. See `porting.qemu/README.md` for terminal and GUI options.

### Run inference, reject errors, and recover

The repository includes a tiny GGUF model, an operator cubin, and a reference token sequence, so this check needs no large model download:

```sh
python3 tools/edge/run_edge202_guest.py \
  --source-dir "$PWD" \
  --image "$PWD/porting.qemu/system/root_aarch64.img" \
  --output-dir /tmp/ewokos-edge-check
```

Use a new, nonexistent output directory. The runner performs one AArch64 cold boot and checks that:

1. Input `1,5,9` produces exactly `ids: 177 106 177`.
2. Malformed input, token ID 256, and an invalid model each fail explicitly.
3. The valid inference then succeeds again with the same token IDs.
4. Logout completes and QEMU exits with status 0.

The machine-readable result is written to `/tmp/ewokos-edge-check/result.json`. It records the source revision, model/cubin/image hashes, command output, and QEMU exit status. Archive builds can use `.edge-source-revisions.txt` when no `.git` directory is present.

## What changed in ewokos-learn

| Area | Work in this snapshot | How to inspect it |
|---|---|---|
| Source organization | Consolidated the main, hardware, and projects trees into one plain Git repository | Clone normally; no submodule or hidden source dependency |
| AArch64 edge AI | Added a deterministic model/cubin fixture and a guest runner covering success, bad input, bad model, and recovery | `tools/edge/run_edge202_guest.py` |
| virtfs | Batched verified reads while retaining per-block content checks | `tools/edge/` virtfs entries and the measurements below |
| CPU inference | Optimized the fixed Qwen CPU path without changing output IDs or bypassing load/prefill/RSS guards | `projects/llm/`, `tools/edge/run_qwen_cpu_perf.sh` |
| Graphics | Reduced macgl CPU fragment time with paired pixel and RSS checks | `projects/opengl/` and its formal measurement tools |
| Storage recovery | Fixed AHCI/NVMe boot-BAR restoration, bounded NVMe completion waits, and negative exit-status handling | `hardwares/x86/kernel/scripts/matrix_run.sh` and the x86 storage drivers |
| Service recovery | Rechecked SSH restart, HTTP 400 recovery, and NFS absence/recovery | Existing network service and recovery entry points |
| Code hygiene | Removed unused `kmalloc_vm/kfree_vm`; fixed an SDL signed-shift UB with byte-identical RGBA output | x86 kernel symbol table and the SDL alpha path |
| Publication safety | Removed real wireless settings and fixed private keys; retained first-boot SSH host-key generation and license notices | Example network configs and `LICENSE` files |

This is a snapshot of a completed engineering round, not a promise that every upstream platform or feature has been retested.

## Measured results

The original A values are preserved baselines; current B was rebuilt and measured under the frozen configurations. These results describe only the listed carriers.

| Dimension | Original A | ewokos-learn B | Result |
|---|---:|---:|---|
| virtfs verified 1 MiB reads | 7.691376 MiB/s | 14.604884 MiB/s | **+89.886%**, above the 2.106618 MiB/s noise band |
| Qwen3-4B Q4_K_M, Linux x86_64 CPU | 0.147472 tok/s | 0.160300 tok/s | **+8.699%**; decode time **−8.002%** |
| macgl CPU fragment, macOS arm64 | 326.338 ms | 247.372 ms | **−78.966 ms (24.198%)**, above the 75.324 ms noise band |

Correctness guards passed alongside the timings: virtfs block checks; Qwen output IDs, load/prefill/RSS, and HTTP recovery; macgl pair direction, paired benefit, RSS, and pixel comparisons.

The final clean clone also passed the complete AArch64 boot → inference → error → recovery loop at source revision `0bd1f2b6`, with exact reference token IDs and QEMU exit status 0. Additional checks passed for AHCI/NVMe reinsert and remount, all seven x86 HDD boot cases, SSH/NFS/HTTP recovery, and x86 legacy-symbol removal.

## A practical learning path

Read the system in the same order in which it becomes observable:

1. **Build and boot**: `porting.qemu/README.md`, then `porting.qemu/system/` and `porting.qemu/kernel/`.
2. **Kernel fundamentals**: `kernel/kernel/src/` for processes, scheduling, memory, IPC, interrupts, and syscalls.
3. **User-space system services**: `system/basic/sys/` for `init`, `core`, `vfsd`, and filesystem services.
4. **Machine boundaries**: `hardwares/*/kernel/` and `hardwares/*/system/` for boot glue, BSPs, drivers, and rootfs composition.
5. **Edge compute**: `projects/kuda/` for compute backends and `projects/llm/` for inference.
6. **Verification as part of the design**: `tools/edge/` and the machine test recipes for expected output, negative cases, and recovery.

The key architectural idea inherited from EwokOS is that drivers and services are user processes. Keeping them outside the kernel makes service replacement and failure recovery concrete experiments rather than abstract claims.

## Repository map

```text
├── kernel/             # Microkernel core, architecture layers, loader, kernel libraries
├── system/             # Base userland, networking, GUI, X, platform build rules
├── hardwares/          # Machine kernels, BSPs, drivers, images, deployment recipes
├── projects/           # KUDA, LLM, OpenCL, OpenGL, Vulkan, applications, media
├── porting.qemu/       # Recommended first AArch64/ARM QEMU build and boot flow
├── tools/              # Image, build, inference, and verification tools
└── docs/               # Architecture notes, project conventions, and wiki topics
```

## Validation boundaries

- Directly rechecked here: AArch64 QEMU, x86 AHCI/NVMe and boot matrices, Linux host Qwen CPU inference, and macOS arm64 CPU graphics.
- Not newly measured: physical boards, CUDA/TensorRT comparisons, GPU lookups, and targets requiring unavailable hardware.
- Upstream board and accelerator figures remain upstream references; they are not presented as new `ewokos-learn` measurements.
- Historical host failures or unrun cases are not converted into passes by omission.

## Security, upstream, and license

- Do not commit real Wi-Fi configuration, SSH host keys, fixed private keys, user credentials, or cloud connection details. Use the provided example network configuration and local secret injection.
- SSH host keys are generated on first boot or injected locally. Optional wolfSSL test directories containing embedded fixed test keys are excluded from this publication.
- Third-party code retains its original license and provenance notices. See `LICENSE` and the license files in third-party directories.
- Upstream: **[https://github.com/MisaZhu/ewokos](https://github.com/MisaZhu/ewokos)**. Original author: **Misa.Z <misa.zhu@gmail.com>**.
- This learning snapshot: **[https://github.com/xinzhuwang-wxz/ewokos-learn](https://github.com/xinzhuwang-wxz/ewokos-learn)**.

Use this repository to learn by changing one observable path at a time: build it, run it, check the output, then measure again.
