# EwokOS 原版性能榜单与测量矩阵

本目录恢复公开历史参照并提供受护栏约束的 A/B harness。**票 10 没有执行 Orin、Adreno、QEMU 或 AutoDL 性能测量，也没有下载多 GB 模型。** 下表全部来自公开文章或仓内历史记录，不是本轮实测，不是通过阈值。机器可读事实、缺失字段、访问缺口和后续票建议见 `upstream_matrix.json`。

## 1. 原版公开榜单（历史参照）

来源：[EwokOS Is Setting CUDA Free](https://dev.to/yorkie/ewokos-is-setting-cuda-free-k2l)，2026-12-04。文章说明同一台 8 GB Jetson Orin Nano Super 双启动 EwokOS/Linux，llama.cpp 使用 CUDA backend，TensorRT Edge-LLM 为 0.12.0，名义上均为 4-bit，单位是 decode tok/s。

| Model / Workload | EwokOS KUDA | llama.cpp | TensorRT | 本轮状态 |
|---|---:|---:|---:|---|
| Llama-3.2-1B — Prose | 100.52 | 65.66 | 67.92 | 未实测 |
| Llama-3.2-1B — Repetition | 101.21 | 66.03 | 68.73 | 未实测 |
| Llama-3.2-1B — Long conversation | 98.51 | 65.22 | 68.37 | 未实测 |
| Qwen3-4B — Prose | 29.85 | 20.10 | 26.50 | 未实测 |
| Qwen3-4B — Repetition | 29.86 | 20.10 | 26.47 | 未实测 |
| Qwen3-4B — Long conversation | 28.92 | 19.79 | 26.30 | 未实测 |
| Gemma4-E4B — Prose | 21.95 | —（文章称内存不足、加载失败） | —（未报告） | 未实测 |
| Gemma4-E4B — Repetition | 20.64 | —（文章称内存不足、加载失败） | —（未报告） | 未实测 |
| Adreno 690 Gemma4-E4B — workload 未指明 | 14.29 | 未报告 | 未报告 | 未实测；workload=`missing` |

文章另报告：Gemma4 复述与参考文本完全一致；EwokOS 启动后常驻约 330 MB，Linux 常驻约 1.5 GB，Gemma4 设备侧占用 4.64 GiB。这些也仅为历史陈述。

## 2. 恢复完整度与 `missing`

原始配置没有随公开榜单完整发布。本票沿 `projects/llm`、Q8B 文档、GitHub 提交历史和 Hugging Face 公共元数据恢复如下；公开元数据仅取 JSON，没有下载模型字节。

| 模型 | 原榜精确 SHA-256 | 已恢复事实 | 结论 |
|---|---|---|---|
| Llama-3.2-1B-Instruct Q4_K_M | **missing** | 仓内只有 807 MB / 0.74 GiB 和文件名。bartowski、unsloth、hugging-quants 三个同名公开文件分别为 `6f85a640…df83`、`3f5a2242…dcc1`、`1d0e9419…2ce3`，尺寸也不同。 | 不得任选一个冒充原榜文件；三个完整哈希和尺寸保存在 JSON 的 candidates。 |
| Qwen3-4B-Instruct-2507 Q4_K_M | `3605803b982cb64aead44f6c1b2ae36e3acdb41d8e46c8a94c6533bc4c67e597` | 历史 `qwen/scripts/fetch_model.sh` 指定 unsloth 仓库并读取 HF LFS SHA-256；旧 handover 记录同一 `3605803b…` 前缀；公开元数据给出 2,497,281,120 bytes 和完整哈希。 | 强关联恢复；仍需原板文件复核，未把“元数据匹配”写成已执行板测。 |
| gemma-4-E4B-it Q4_K_M | **missing** | 找到 unsloth 同名候选：4,977,171,584 bytes，`85a896a047553e842f25297ee5b031d64ff30147d9c4af17b1e4b394cd1fab87`。 | 文章和仓内文件名/尺寸未直接证明该仓库就是原榜来源，只保留为候选。 |

以下字段在**所有原榜行**均未完整恢复，不能编造默认值代替：

- 精确 prompt/多轮 history 字节及 SHA-256、prompt token 数、生成 token 数、ctx、采样参数、EOS 行为。
- KUDA 与 llama.cpp 的原始提交/构建版本，以及三种运行时的二进制、cubin/engine 哈希。
- 每个模型×负载×运行时的原始命令、原始日志、参考输出文本/token IDs 和输出哈希。
- TensorRT 仅恢复到 Edge-LLM `0.12.0`；JetPack/CUDA 包版本、转换与量化方法、engine 构建和运行命令仍是 `missing`。
- Gemma4 的 TensorRT 只有表格中的 `—`，不能推断它也发生了与 llama.cpp 相同的加载失败。

仓内的 `Count from 1 to 30 separated by commas.`、`--temp 0`、64/96/1000-token 记录是其他回归探针，不是原榜散文/复述/长对话配置。Q8B 的 Llama 50.70/50.20 与 Qwen 15.85/15.59 tok/s 历史板测也只作独立参照；Git 提交 `c4471ac0…` 的 Gemma4 repeat off 14.31 与文章 14.29 不同，不能拼接成一套命令。

## 3. 证据效力

| 载体 | 可接受证据 | 禁止推论 |
|---|---|---|
| QEMU | 客体功能、确定性输出和相对回归 | 不得作为 Orin/Adreno 性能或 FINAL 板端通过依据 |
| 云端/本地 host | 构建、harness、协议和 host-only 检查 | 不得包装成板端吞吐、延迟或内存成绩 |
| Orin Nano Super | 同一物理板、固定双启动配置的原始日志与输出 | 不由历史文章、QEMU 或 host 数字替代 |
| Radxa Dragon Q8B / Adreno 690 | 对应物理板的串口/PXE/NFS 记录与输出 | 不外推 Orin，也不与不同模型/负载混表 |

## 4. 冻结的 A/B 契约（原版物理重放为未来可选项）

原版三方比较直接引用历史数字，当前不重跑。以下规则用于本轮重构旧/新同配置A/B；若未来自愿补做物理原榜重放，也沿用这些护栏。

1. 每个实验至少五组，五组时顺序固定为 `AB / BA / AB / BA / AB`；更多组必须从首对 AB 起继续逐对严格反转顺序（六组以 BA 结束，七组以 AB 结束），不得连续同序或改为 BA 起始。`warmups >= 1`，即 A、B 各至少一次 warmup，不计入样本。Orin 上 gpud 启动后的第一次运行另按既有 handover 排除。Llama/Qwen 的每个负载分别做 KUDA↔llama.cpp、KUDA↔TensorRT 两组五对实验，不把不同运行时合并求中位数；优化实验则固定 A=clean rebuild baseline、B=candidate。
2. 同板、同启动周期（运行时允许时）、同 gpud/服务代次、安静桌面和后台负载；记录电源模式、时钟、温度、镜像/运行时/模型哈希及加载方式。模型加载不计入 decode，profile 与非 profile 不比较。主指标是 decode generated tok/s；prefill、内存和模型加载时间分别作为独立实验/报告维度，不合成为单一分数。
3. 先冻结 prompt、history、生成 token 数、ctx、采样、EOS 和输出参考。原榜 baseline 不启用投机解码，除非恢复原配置证明其已启用；`generated_tokens` 与 `decode_steps` 分开保存。
4. 每次计时前必须通过输出 SHA-256/token ID 校验；复述必须逐字匹配冻结参考。全部测量结束后拒绝一次无效输入，再成功完成一次有效请求，恢复输出同样校验。
5. 报告全部原始值、中位数、min/max、MAD 和逐对比值。默认噪声带与容许回归为：

   ```text
   noise_band = max(max(A)-min(A), 1.4826*MAD(A),
                    abs(median(A))*noise_floor_fraction)
   noise_floor_fraction = 0.01
   fixed_size=true 时 noise_band = 0（固定字节数产物直接比较）
   allowed_regression = noise_band
   improvement = higher-is-better ? median(B)-median(A)
                                  : median(A)-median(B)
   accept = improvement > noise_band 且所有输出/恢复护栏通过
   no_regression = improvement >= -noise_band 且所有护栏通过
   ```

   这是五组样本的冻结工程门槛，不宣称为置信区间。慢异常值不得事后删除；只能因预先声明的硬件故障整轮作废，并保留原始记录。

## 5. Harness 用法

仅需 Python 3 标准库。先审计历史矩阵，再 dry-run 示例实验：

```sh
python3 tools/edge/benchmark/benchmark.py audit \
  --matrix tools/edge/benchmark/upstream_matrix.json
python3 tools/edge/benchmark/benchmark.py dry-run \
  --config tools/edge/benchmark/example_experiment.json
```

本地 fixture 可实际验证五组交错顺序、逐次输出哈希、无效输入后恢复和统计计算。它不是性能负载，`evidence_class=fixture_only`：

```sh
python3 tools/edge/benchmark/benchmark.py run \
  --config tools/edge/benchmark/example_experiment.json \
  --output-dir .scratch/edge/evidence/10/fixture-run
python3 tools/edge/benchmark/benchmark.py analyze \
  --results .scratch/edge/evidence/10/fixture-run/results.json
```

真实实验应复制示例 JSON 并替换平台、证据级别、两个 arm 的命令和预期输出哈希。输出目录必须不存在，防止覆盖证据。命令是 argv 数组，不经过 shell；可用占位符 `{run_dir}`、`{arm}`、`{pair}`、`{role}`、`{output_dir}`。

每个运行时适配器必须在自己的 run 目录写：

```json
{
  "value": 100.52,
  "output_file": "output.txt",
  "generated_tokens": 64,
  "decode_steps": 64,
  "decode_ms": 636.0,
  "prefill_ms": 190.0,
  "runtime_metadata": {"version": "exact recovered version"}
}
```

`value` 是已按冻结定义计算的主指标，不是上面的历史示例值；`output.txt` 只含待校验的生成文本/规范 token IDs，不能混入时间戳日志。harness 对每次输出重新计算 SHA-256，不匹配即判无效，不采纳速度。stdout/stderr 原样保存，适配器不需要伪造统一日志格式。

## 6. 非 AI 全维度引用（由票 03 实测）

票 10 不重复建设系统基线，只在矩阵中要求票 03 提供：clean build 时间、kernel/rootfs 字节数与哈希、冷启动到 shell 延迟、启动/负载内存、IPC 往返、VFS 固定输入延迟/吞吐，以及票 02 Iris 固定输入的计算延迟、参考输出和错误恢复。现有入口包括 `ipc_call`、`vfs_readfile/read`、`clock_gettime(CLOCK_MONOTONIC)` 和 `/bin/sysinfo`。所有系统维度沿用同一五组交错、噪声带和护栏契约；固定字节数直接比较。

## 7. 当前验收决策与历史访问缺口

2026-12-07 维护者明确：原版及其CUDA/TensorRT对照已经测过的数字直接带来源搬入历史基线，本轮**不重跑原版三方矩阵，也不要求物理板复测**。12/13/14及其它缺板专属票保持deferred/non-blocking，不阻塞04/05/06。缺失prompt、模型或运行时字段仍如实保留，防止把新配置冒称原榜，但不再作为当前FINAL前置。

当前资源下的工作是测重构后的可执行指标：同载体同配置有可比旧/新数据时按第4节A/B契约计算收益；否则并列展示历史原值和本轮新值，不跨硬件硬算提升。至少三个不同收益维度仍须实测，其中一项为非AI系统路径；物理板推理不再强制。若未来获得板卡，可按原冻结契约增强复测，但不影响本轮无板终验。

## 8. 关口票据完整性

```sh
PYTHONDONTWRITEBYTECODE=1 python3 tools/edge/benchmark/test_gate_audit.py
PYTHONDONTWRITEBYTECODE=1 python3 tools/edge/benchmark/gate_audit.py
```

`gate_audit.py`只读全部数字票号文件，排除04/06两个关口文件本身，检查每个`Blocked by`均有对应票据和`Progress`，再排除明确登记的Deferred类别。三位数票号、缺失进度、重复票号和缺失依赖均会失败，防止用手工枚举漏掉后续问题。输出是当前开放适用关口，不代表这些关口或FINAL已通过。
