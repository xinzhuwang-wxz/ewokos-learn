# ewokos-learn

> [English](README.md) | **中文**

**[在线源码精读：从系统启动到边缘推理恢复](https://xinzhuwang-wxz.github.io/ewokos-learn/reading/)**

**一个面向学习与复现实验的 EwokOS 源码树，包含可重建系统、实测优化和可观察的故障恢复。**

本仓库基于 **[MisaZhu/ewokos](https://github.com/MisaZhu/ewokos)**，原作者为 **Misa.Z**。它是独立维护的学习型源码快照，不是上游镜像，也不替代原项目；上游最新开发和作者动态请以 [EwokOS 原仓库](https://github.com/MisaZhu/ewokos) 为准。

## 为什么有 ewokos-learn

`ewokos-learn` 把一轮精简、优化和恢复工程整理成别人能够直接阅读、构建和核对的源码：

- **一次克隆即完整源码**：`hardwares/` 和 `projects/` 已收为普通目录，不依赖子模块、内部 worktree 或额外源码包。
- **改动可以实际运行**：存储热插拔与重挂恢复、服务重启、客体固定推理和针对性性能优化都有真实入口。
- **数字同时给出边界**：A/B 结果注明载体、正确性护栏和未测项目，不把局部收益写成所有硬件的普遍结论。
- **保留源码而非过程堆积**：内部票据、凭据、构建镜像、云端文件和庞大的研究过程产物不进入发布仓库。

微内核架构和广泛的平台支持来自上游 EwokOS；本仓库主要交付下文所列的整理、优化、恢复和学习路径。

## 从一条完整验证闭环开始

### 环境要求

AArch64 QEMU 示例需要：

- POSIX 构建环境、`make` 和 Python 3
- `aarch64-none-elf-gcc`
- `qemu-system-aarch64`
- `e2cp` 和 `e2fsck`，通常来自 e2tools/e2fsprogs

其它机器端口使用各自的交叉工具链和构建配方。

### 构建并启动

```sh
git clone https://github.com/xinzhuwang-wxz/ewokos-learn.git
cd ewokos-learn

make -C porting.qemu/system x
make -C porting.qemu/system sd
make -C porting.qemu/kernel PAGE_SIZE=64k
make -C porting.qemu/kernel run-headless PAGE_SIZE=64k
```

不需要执行 `git submodule update`。终端和 GUI 配置见 `porting.qemu/README.md`。

### 验证推理、错误拒绝与恢复

仓库已经包含微型 GGUF、算子 cubin 和参考 token 序列，这项检查无需下载大模型：

```sh
python3 tools/edge/run_edge202_guest.py \
  --source-dir "$PWD" \
  --image "$PWD/porting.qemu/system/root_aarch64.img" \
  --output-dir /tmp/ewokos-edge-check
```

请使用一个尚不存在的输出目录。runner 会在同一次 AArch64 冷启动中检查：

1. 输入 `1,5,9` 精确产生 `ids: 177 106 177`；
2. malformed 输入、token ID 256 和非法模型分别明确失败；
3. 随后合法推理再次成功，输出相同 token IDs；
4. 正常 logout，QEMU 退出码为 0。

机器可读结果位于 `/tmp/ewokos-edge-check/result.json`，记录源码版本、模型/cubin/镜像哈希、命令输出和 QEMU 退出状态。对于没有 `.git` 的源码归档，runner 可以读取 `.edge-source-revisions.txt` 核对源码身份。

## ewokos-learn 做了哪些改动

| 方向 | 本快照中的工作 | 查看与复验入口 |
|---|---|---|
| 源码组织 | 主仓、hardwares 和 projects 合并为一个普通 Git 源码树 | 正常 clone 即可，无子模块或隐藏源码依赖 |
| AArch64 边缘 AI | 加入固定模型/cubin 与客体 runner，覆盖成功、非法输入、非法模型和恢复 | `tools/edge/run_edge202_guest.py` |
| virtfs | 对校验读取进行批量化，同时保留逐块内容检查 | `tools/edge/` 中 virtfs 入口及下方实测 |
| CPU 推理 | 优化固定 Qwen CPU 路径，不改变输出 IDs，不跳过 load/prefill/RSS 护栏 | `projects/llm/`、`tools/edge/run_qwen_cpu_perf.sh` |
| 图形 | 降低 macgl CPU fragment 耗时，并保留配对像素和 RSS 检查 | `projects/opengl/` 及正式测量工具 |
| 存储恢复 | 修复 AHCI/NVMe 启动 BAR 恢复、NVMe 有界完成等待和负退出码保留 | `hardwares/x86/kernel/scripts/matrix_run.sh` 与 x86 存储驱动 |
| 服务恢复 | 复验 SSH 重启、HTTP 400 后恢复、NFS 缺失后恢复 | 既有网络服务和恢复入口 |
| 代码清理 | 删除未使用的 `kmalloc_vm/kfree_vm`；修复 SDL 有符号移位 UB，四组 RGBA 输出逐字节一致 | x86 内核符号表与 SDL alpha 路径 |
| 发布安全 | 移除真实无线配置和固定私钥，保留首启 SSH host key 生成及许可证说明 | 网络配置示例和各 `LICENSE` 文件 |

这是已完成一轮工程的学习快照，不表示上游每个平台和功能都在本轮重新测试过。

## 实测结果

原版 A 使用保留的基线数字，当前 B 按冻结配置重新构建和测量。结果只适用于列出的载体，不外推为所有环境的收益。

| 维度 | 原版 A | ewokos-learn B | 结果 |
|---|---:|---:|---|
| virtfs 1 MiB 校验读取 | 7.691376 MiB/s | 14.604884 MiB/s | **+89.886%**，超过 2.106618 MiB/s 噪声带 |
| Qwen3-4B Q4_K_M，Linux x86_64 CPU | 0.147472 tok/s | 0.160300 tok/s | **+8.699%**；decode 降低 **8.002%** |
| macgl CPU fragment，macOS arm64 | 326.338 ms | 247.372 ms | **−78.966 ms（24.198%）**，超过 75.324 ms 噪声带 |

计时之外，正确性护栏同时通过：virtfs 逐块检查；Qwen 输出 IDs、load/prefill/RSS 和 HTTP 恢复；macgl 配对方向、配对收益、RSS 和像素对照。

最终完整克隆在源码版本 `0bd1f2b6` 上再次通过 AArch64 启动 → 推理 → 错误 → 恢复闭环，参考 token IDs 完全一致，QEMU 退出码为 0。AHCI/NVMe 重插与重挂、x86 HDD 七项启动、SSH/NFS/HTTP 恢复以及 x86 旧符号移除检查也均通过。

## 推荐的源码学习路径

按系统逐步变得可观察的顺序阅读：

1. **构建与启动**：先读 `porting.qemu/README.md`，再看 `porting.qemu/system/` 和 `porting.qemu/kernel/`。
2. **内核基础**：在 `kernel/kernel/src/` 阅读进程、调度、内存、IPC、中断和系统调用。
3. **用户态核心服务**：在 `system/basic/sys/` 阅读 `init`、`core`、`vfsd` 和文件系统服务。
4. **机器边界**：在 `hardwares/*/kernel/` 和 `hardwares/*/system/` 阅读启动胶水、BSP、驱动和 rootfs 组合方式。
5. **边缘计算**：在 `projects/kuda/` 阅读计算后端，在 `projects/llm/` 阅读推理路径。
6. **把验证当作设计的一部分**：通过 `tools/edge/` 和各机器测试配方理解期望输出、负例和恢复。

从上游继承的关键架构思想是：驱动和服务作为用户进程运行。把它们放在内核之外，使服务替换和故障恢复成为可以亲手验证的实验，而不是抽象口号。

## 仓库结构

```text
├── kernel/             # 微内核核心、架构层、加载器与内核库
├── system/             # 基础用户态、网络、GUI、X 与平台构建规则
├── hardwares/          # 机器内核、BSP、驱动、镜像与部署配方
├── projects/           # KUDA、LLM、OpenCL、OpenGL、Vulkan、应用与媒体
├── porting.qemu/       # 推荐首先使用的 AArch64/ARM QEMU 构建启动流程
├── tools/              # 镜像、构建、推理和验证工具
└── docs/               # 架构说明、项目约定与 wiki 专题
```

## 验证边界

- 本轮直接复验：AArch64 QEMU、x86 AHCI/NVMe 与启动矩阵、Linux host Qwen CPU 推理、macOS arm64 CPU 图形。
- 本轮没有重新测量：物理板卡、CUDA/TensorRT 对比、GPU lookups，以及需要不可用硬件的目标。
- 上游板卡和加速器数字仍是上游参照，不冒充 `ewokos-learn` 的新实测。
- 历史 host 失败和未运行项目不会因为省略描述而变成通过。

## 安全、上游与许可

- 不提交真实 Wi-Fi 配置、SSH host key、固定私钥、用户凭据或云端连接信息。使用仓库中的网络配置示例，在本地注入秘密。
- SSH host key 在首启生成或本地注入。包含内嵌固定测试密钥的可选 wolfSSL 测试目录未纳入本发布。
- 第三方代码保留原许可证和来源说明，详见 `LICENSE` 及第三方目录中的许可文件。
- 上游：**[https://github.com/MisaZhu/ewokos](https://github.com/MisaZhu/ewokos)**；原作者：**Misa.Z <misa.zhu@gmail.com>**。
- 本学习快照：**[https://github.com/xinzhuwang-wxz/ewokos-learn](https://github.com/xinzhuwang-wxz/ewokos-learn)**。

建议用本仓库一次修改一条可观察路径：构建、运行、核对输出，然后再测量。
