# EwokOS

> [English](README.md) | **中文**

EwokOS 是一个面向边缘计算与操作系统学习的轻量级微内核系统。它不是 Linux 的改造版本：内核、用户空间服务、窗口系统和原生 `libewoksys` 均由项目实现，并在此之上集成可移植第三方库。

本仓库是整理后的**完整普通源码树**：`hardwares/` 和 `projects/` 已直接纳入，不再依赖子模块、额外源码包或内部工作目录。

## 目录

- [项目特点](#项目特点)
- [快速开始](#快速开始)
- [可复现验证](#可复现验证)
- [性能复测结果](#性能复测结果)
- [源码结构](#源码结构)
- [系统架构](#系统架构)
- [平台与能力边界](#平台与能力边界)
- [安全与发布约定](#安全与发布约定)
- [文档与许可](#文档与许可)

## 项目特点

- **微内核与可组合用户态**：内核负责调度、内存、中断、IPC、信号与系统调用；文件系统、网络、显示和大多数驱动以用户服务实现。
- **完整的系统栈**：提供 shell、VFS、ext2/ext3、类 X 桌面、网络服务，以及面向 QEMU、x86、ARM、AArch64 和 RISC-V 的机器移植。
- **面向边缘 AI**：KUDA 提供 CUDA 驱动 API 兼容层；OpenCL、Vulkan、GLES2/EGL 与 CPU 回退让相同应用可以使用不同计算后端。
- **可实际验证**：从源码构建 AArch64 镜像，在 QEMU 中完成启动、固定推理、非法输入拒绝及恢复，而不仅是静态展示代码。
- **适合阅读与实验**：按机器组织构建配方，便于从启动、驱动、VFS、IPC 到应用层逐层学习和修改。

## 快速开始

### 环境要求

AArch64 示例需要：

- POSIX 构建环境、`make`、Python 3
- `aarch64-none-elf-gcc`
- `qemu-system-aarch64`
- `e2cp`、`e2fsck`（通常来自 e2tools/e2fsprogs）

不同机器端口使用不同交叉工具链，请同时参考目标目录下的 `README` 和 `Makefile`。

### 获取源码

```sh
git clone https://github.com/xinzhuwang-wxz/ewokos-learn.git
cd ewokos-learn
```

不需要执行 `git submodule update`，仓库已包含全部所需源码。

### 构建并启动 AArch64 virt

```sh
make -C porting.qemu/system x
make -C porting.qemu/system sd
make -C porting.qemu/kernel PAGE_SIZE=64k
make -C porting.qemu/kernel run-headless PAGE_SIZE=64k
```

`x` 构建完整用户态，`sd` 生成 ext3 根文件系统，`kernel` 生成内核。`run-headless` 使用当前机器配方启动 QEMU；终端类型和 GUI 配置也可以参考 `porting.qemu/README.md`。

登录后可执行：

```sh
ls /
cat /etc/passwd
echo EWOK_OK
```

## 可复现验证

### 边缘 AI 推理与错误恢复

仓库包含固定的微型 GGUF、算子 cubin 和参考 token 序列，无需下载大模型。完成上述构建后，在一个新的输出目录执行：

```sh
python3 tools/edge/run_edge202_guest.py \
  --source-dir "$PWD" \
  --image "$PWD/porting.qemu/system/root_aarch64.img" \
  --output-dir /tmp/ewokos-edge-check
```

该入口在同一冷启动中验证：

1. 固定输入产生 `ids: 177 106 177`；
2. malformed 输入和越界 token 被明确拒绝；
3. 非法模型返回明确错误；
4. 合法推理随后再次成功；
5. 正常 logout，QEMU 退出码为 0。

输出目录必须不存在，避免旧结果覆盖新证据。脚本也支持从 `.edge-source-revisions.txt` 读取归档源码身份，不要求归档目录一定是 Git 工作区。

### 其它验证入口

- `tools/edge/run_qwen_cpu_perf.sh`：固定 Qwen 模型、输入、CPU 核与输出 IDs 的 A/A、A/B 测量。
- `hardwares/x86/kernel/scripts/matrix_run.sh`：x86 BIOS/UEFI、IDE/AHCI 启动矩阵。

其它性能入口可按对应机器和工具目录复现；发布不包含研究过程的原始输出。发布仓库只保留源码与必要测试资产。

## 性能复测结果

以下结果来自本分支的相同载体、相同配置 A/B。原版 A 的公开基线直接复用，当前 B 重新构建和测量；不把跨硬件数字解释成普遍收益。

| 维度 | 原版 A | 当前 B | 结果 |
|---|---:|---:|---|
| virtfs 1 MiB 批量读取 | 7.691376 MiB/s | 14.604884 MiB/s | **+89.886%**，超过 2.106618 MiB/s 噪声带 |
| Qwen3-4B Q4_K_M，Linux x86_64 CPU | 0.147472 tok/s | 0.160300 tok/s | **+8.699%**；decode 降低 **8.002%** |
| macgl CPU fragment，macOS arm64 | 326.338 ms | 247.372 ms | **−78.966 ms（24.198%）**，超过 75.324 ms 噪声带 |

正确性护栏同时通过：virtfs 每次读取逐块校验；Qwen 输出 IDs、load/prefill/RSS、400 后恢复均通过；macgl 五对方向、配对收益、RSS 与像素对照均通过。

其它精简与恢复结果包括：

- AHCI/NVMe 挂载、读写、同步、卸载重挂、移除错误、重插与冷启动回读；x86 HDD 七项启动矩阵全部通过。
- 删除未使用的 `kmalloc_vm/kfree_vm` 实现，当前 x86 内核符号表不再包含这些旧接口。
- SDL alpha 有符号移位 UB 已修复，四组 RGBA 输出逐字节一致。

板卡、CUDA/TensorRT 的历史数据只作为来源基线，不冒充本分支在当前资源上的实测。GPU lookups 和物理板专属项目未在本轮复测。

## 源码结构

```text
├── kernel/             # 内核核心、架构层、启动加载与内核侧库
├── system/             # 基础用户态、GUI、网络、X 与平台构建规则
├── hardwares/          # 各机器的内核、BSP、驱动、镜像与部署配方
├── projects/           # KUDA、LLM、OpenCL、OpenGL、Vulkan、应用与媒体项目
├── porting.qemu/       # 推荐的 AArch64/ARM QEMU 构建与运行入口
├── tools/              # 构建、镜像和复验工具
└── docs/               # 架构、项目约定与 wiki 文档
```

常用入口：

- `kernel/kernel/src/`：调度、进程、IPC、MMU、IRQ 与系统调用。
- `system/basic/sys/`：`init`、`core`、`vfsd` 和文件系统服务。
- `hardwares/*/kernel/`：机器启动与 BSP。
- `hardwares/*/system/`：驱动、用户服务、init 和 rootfs 配方。
- `projects/llm/`：推理引擎、模型工具与 host/guest 测试。
- `projects/kuda/`：计算后端与 CPU 模拟路径。

## 系统架构

系统按以下层次组织：

1. **内核与架构层**：内存、调度、中断、IPC、信号、SMP 和 syscall。
2. **核心服务层**：`init`、`core`、`vfsd`、存储与设备服务。
3. **机器层**：BSP、驱动、启动介质、控制台和部署脚本。
4. **通用用户态**：shell、C 库、网络、显示、窗口系统与桌面应用。
5. **计算与应用层**：KUDA、LLM、OpenCL、OpenGL、Vulkan 及其它 `projects` 应用。

驱动和服务是普通用户进程，可以在退出后由替代实现重新注册。这个边界让内核保持较小，也让驱动修复和恢复可以独立验证。

## 平台与能力边界

当前源码覆盖：

- ARM、AArch64、RISC-V 和 x86/x86_64；
- QEMU、Raspberry Pi 家族、Qualcomm 8gen3、Jetson Orin Nano、x86 与多种嵌入式目标；
- ext2/ext3、VFS、显示、输入、网络与动态加载等能力。

不同平台的验证深度不同。本分支在现有资源下重点复验了：

- AArch64 QEMU 启动与推理恢复；
- x86 AHCI/NVMe 与启动矩阵；
- Linux host 的 Qwen CPU 推理；
- macOS arm64 host 的 CPU 图形路径。

没有物理板卡的项目不写成板端通过；历史硬件结果请参考对应 wiki 和原始说明，不与本轮 QEMU/host 结果混用。

## 安全与发布约定

- 不提交真实 Wi-Fi 配置、SSH host key、固定私钥或用户凭据。
- WLAN 使用 `network.json.example` / `wifi.network.json.example`，实际配置只在本地生成并忽略。
- SSH host key 可通过首启生成或本地注入；注入文件不得进入源码仓库。
- 发布快照只保留明确许可的字体和测试资产；wolfSSL 中含固定测试密钥的可选测试目录不纳入本发布。
- 第三方代码保留原有许可证和来源说明。本项目不是 Linux 或其发行版的衍生版本。

## 文档与许可

- `docs/02-project.md`：构建、验收和性能测量约定。
- `docs/wiki/`：系统架构、启动、驱动、GPU 与平台专题。
- `AGENTS.md`：源码维护和验证约定。
- `LICENSE`：主项目许可；各第三方目录同时保留其自身许可文件。

原作者：Misa.Z <misa.zhu@gmail.com>

欢迎围绕可复现构建、驱动、用户服务和边缘计算路径阅读、修改和验证。
