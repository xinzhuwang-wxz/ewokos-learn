# kuda — CUDA driver-API style GPU compute library

In-house GPU compute driver API library **libkuda** (named independently
of NVIDIA's CUDA trademark). Types, enums and function signatures follow
NVIDIA's driver API (`cu*` style, `_v2` aliases), so CUDA driver-API
sources compile against it largely unchanged.

## M0 scope

Implemented: init / device / context, **cubin module load**, function
query, memory management, kernel launch, streams and events; the cubin
loader, QMD builder and API dispatch are fully functional without a GPU.

Not implemented: PTX JIT (compile offline with `nvcc -cubin`),
arrays/textures, graphics interop, unified memory, IPC, graphs. Hardware
paths return `KUDA_ERROR_NOT_SUPPORTED` until the nvgpu GR driver (M1)
lands.

Deviations from NVIDIA: the current context is process-wide (not
per-thread) and the library is not thread-safe.

| Directory | Content |
|---|---|
| `libs/kuda` | The library (canonical `include/kuda.h` + src + ops) |
| `include` | Compatibility wrappers for the canonical public headers |
| `bin/vectorAdd` | Vector-add executable and its nvcc kernel source |
| `cubin` | Sample cubin / fatbin files (ops, vectorAdd, sm_87) |
| `scripts` | `build_cubins.sh` (offline nvcc compilation of sample kernels) |

## Build

```bash
make ARCH=aarch64 HW=virt   # defaults to aarch64/virt, see projects/make.inc
make clean
```

Library and headers are staged into the shared SDK tree. Generic builds also
install `vectorAdd` and its cubin/fatbin images; run
`vectorAdd /lib/kuda/vectorAdd.sm_87.cubin` in the guest. Passing a second,
invalid image argument checks rejection followed by a successful reload.

With `HW=8gen3` only `libs` is built; the machine BSP owns its Adreno backend
and `kuda_vec_add` test. To regenerate the committed sm_87 images, set `NVCC`
to an external NVIDIA compiler if needed and run `scripts/build_cubins.sh`.
The generic host selftest remains `projects/llm/scripts/run_sim_selftest.sh`.

## Consumers

`projects/llm`'s inference engine dispatches compute through KUDA to the
GA10B GPU (orin.nano via gpud). Background and handover details:
`projects/llm/docs/handover.md`.