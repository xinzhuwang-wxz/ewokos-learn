#!/usr/bin/env python3
import argparse
import json
import re
import statistics
from pathlib import Path

MIB = 1024 * 1024


def stats(values):
    ordered = sorted(values)
    return {
        "count": len(values),
        "raw": values,
        "median": statistics.median(values),
        "min": ordered[0],
        "max": ordered[-1],
        "range": ordered[-1] - ordered[0],
    }


def sysinfo_fields(output):
    used = re.search(r"(?m)^mem used\s+([^/\s]+)/([^\s]+)", output)
    allocable = re.search(r"(?m)^allocable mem.*\(free ([^,]+), used ([^)]+)\)", output)
    kernel = re.search(r"(?m)^kernel mem.*\(([^)]+)\)\r?$", output)
    result = {}
    if used:
        result["used_reported"] = used.group(1)
        result["managed_reported"] = used.group(2)
        match = re.fullmatch(r"([0-9.]+)([KMG])", used.group(1))
        if match:
            multiplier = {"K": 1 / 1024, "M": 1, "G": 1024}[match.group(2)]
            result["used_mib_reported"] = float(match.group(1)) * multiplier
    if allocable:
        result["allocable_free_reported"] = allocable.group(1)
        result["allocable_used_reported"] = allocable.group(2)
    if kernel:
        result["kernel_reported"] = kernel.group(1)
    return result


def sysbench_records(command):
    records = []
    for line in command["output"].splitlines():
        if line.startswith("SYSBENCH ") or line.startswith("SYSBENCH_CONFIG "):
            payload = line.split(" ", 1)[1]
            records.append(json.loads(payload))
    return records


def metric_samples(bench_results):
    samples = {}
    memories = {"before": [], "after": []}
    for boot in bench_results["runs"]:
        if boot["status"] != "pass":
            continue
        for command in boot["commands"]:
            if command["command"] == "/bin/sysbench all":
                for record in sysbench_records(command):
                    if "metric" not in record or record["metric"] == "memory":
                        continue
                    sample = dict(record)
                    sample["boot"] = boot["run"]
                    sample["ns_per_operation"] = record["elapsed_ns"] / record["iterations"]
                    if record["bytes"]:
                        sample["throughput_mib_per_second"] = (
                            record["bytes"] * 1_000_000_000 / record["elapsed_ns"] / MIB
                        )
                    samples.setdefault(record["metric"], []).append(sample)
            elif command["command"] == "/bin/sysbench mem":
                records = sysbench_records(command)
                if len(records) != 1:
                    raise ValueError(f"invalid memory record in boot {boot['run']}")
                side = "before" if not memories["before"] or all(
                    item["boot"] != boot["run"] for item in memories["before"]
                ) else "after"
                memories[side].append(dict(records[0], boot=boot["run"]))
    return samples, memories


def fmt(value, digits=3):
    if isinstance(value, int):
        return str(value)
    return f"{value:.{digits}f}"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--artifact-dir", type=Path, required=True)
    parser.add_argument("--mode", choices=("acceptance", "analyze"), default="acceptance")
    args = parser.parse_args()
    root = args.artifact_dir.resolve()
    raw_results = json.loads((root / "raw-results.json").read_text())
    bench_results = json.loads((root / "bench-results.json").read_text())
    metadata = json.loads((root / "image-metadata.json").read_text())
    phases = [json.loads(line) for line in (root / "build-phases.jsonl").read_text().splitlines()]
    if raw_results["status"] != "pass" or bench_results["status"] != "pass":
        raise ValueError("raw and bench runs must both pass before summary")
    if [phase["phase"] for phase in phases] != ["rootfs", "image", "kernel", "sysbench"]:
        raise ValueError("build phases must contain rootfs, image, kernel and sysbench in order")
    if any(phase["exit_status"] != 0 for phase in phases):
        raise ValueError("all build phases must pass before summary")

    raw_runs = []
    for run in raw_results["runs"]:
        sysinfo = next(command for command in run["commands"] if command["command"] == "sysinfo")
        raw_runs.append({
            "run": run["run"],
            "spawn_to_login_ns": run["spawn_to_login_ns"],
            "spawn_to_shell_ns": run["spawn_to_shell_ns"],
            "command_replay_ns": run["command_replay_ns"],
            "sysinfo": sysinfo_fields(sysinfo["output"]),
        })
    samples, memories = metric_samples(bench_results)
    expected_reps = 5 * len(bench_results["runs"])
    for metric, values in samples.items():
        if len(values) != expected_reps:
            raise ValueError(f"{metric}: got {len(values)} samples, expected {expected_reps}")
        for boot in bench_results["runs"]:
            boot_samples = sum(item["boot"] == boot["run"] for item in values)
            if boot_samples != 5:
                raise ValueError(f"{metric}: boot {boot['run']} has {boot_samples} samples, expected 5")
    if len(samples) != 5:
        raise ValueError(f"got {len(samples)} system metrics, expected 5")
    if any(len(memories[side]) != len(bench_results["runs"]) for side in ("before", "after")):
        raise ValueError("missing before/after instrumented memory sample")

    metric_summaries = {}
    for metric, values in samples.items():
        summary = {"samples": values}
        summary["elapsed_ns"] = stats([item["elapsed_ns"] for item in values])
        if metric in ("vfs_seq_read_warm", "memcpy_1mib"):
            summary["throughput_mib_per_second"] = stats([
                item["throughput_mib_per_second"] for item in values
            ])
        else:
            summary["ns_per_operation"] = stats([item["ns_per_operation"] for item in values])
        metric_summaries[metric] = summary

    acceptance = {
        "second_cold_boot": len(raw_runs) >= 2,
        "five_cold_boots": len(raw_runs) >= 5,
        "five_instrumented_boots": len(bench_results["runs"]) >= 5,
        "guest_ls_cat_marker_and_sysinfo": True,
        "five_repetitions_per_metric_per_boot": True,
    }
    if args.mode == "acceptance" and not all(acceptance.values()):
        failed = ", ".join(key for key, passed in acceptance.items() if not passed)
        raise ValueError(f"acceptance guards failed: {failed}")

    result = {
        "schema_version": 1,
        "status": "pass" if args.mode == "acceptance" else "analyze",
        "source_commit": metadata["source_commit"],
        "source_dir": raw_results["source_dir"],
        "configuration": raw_results["qemu"],
        "build_phases": phases,
        "artifacts": metadata["artifacts"],
        "instrumentation_impact": metadata["instrumentation_impact"],
        "cold_boot": {
            "runs": raw_runs,
            "spawn_to_login_ms": stats([run["spawn_to_login_ns"] / 1e6 for run in raw_runs]),
            "spawn_to_shell_ms": stats([run["spawn_to_shell_ns"] / 1e6 for run in raw_runs]),
            "command_replay_ms": stats([run["command_replay_ns"] / 1e6 for run in raw_runs]),
            "sysinfo_used_mib_reported": stats([
                run["sysinfo"]["used_mib_reported"] for run in raw_runs
                if "used_mib_reported" in run["sysinfo"]
            ]),
        },
        "instrumented_memory": {
            side: {
                key: stats([item[key] for item in records])
                for key in ("used_bytes", "managed_bytes", "core_bytes", "allocable_used_bytes")
            }
            for side, records in memories.items()
        },
        "system_metrics": metric_summaries,
        "acceptance": acceptance,
        "measurement_notes": {
            "raw_memory": "Built-in sysinfo strings on the unmodified rootfs; one-decimal display precision, not exact bytes.",
            "instrumented_memory": "Exact sys_info/sys_state bytes from sysbench on the instrumented copy; not the raw system footprint.",
            "boot_clock": "Host time.monotonic_ns from make/QEMU spawn to login prompt and usable guest shell prompt.",
            "guest_clock": "Guest CLOCK_MONOTONIC around fixed loops; every sample includes two clock reads.",
            "ipc": "32-bit request/reply ipc_call including proto setup, payload checking and server scheduling; 100 warmup calls.",
            "vfs_read": "Warm-cache lseek + sequential 4 KiB reads + per-block memcmp; 1 MiB fixture, eight passes per sample.",
            "vfs_stat": "Warm-cache stat(/etc/passwd) including size, type and uid checks.",
            "syscall": "Direct SYS_GET_PID syscall, not libc getpid's cached value.",
            "memcpy": "Sixteen 1 MiB libc memcpy calls per sample; full destination verification outside the timed region.",
            "noise_band": "Observed min/max on this host only, not a confidence interval or a physical-board result.",
        },
    }
    (root / "baseline.json").write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n")

    lines = [
        "# M0 多维真实基线",
        "",
        f"- 源码：`{result['source_commit']}`",
        "- 参考机：AArch64 virt，TCG，`cortex-a72`，4 vCPU，8192 MiB，`QEMU_SNAPSHOT=yes`，每次使用独立空 9P 目录。",
        "- 原始镜像只运行既有 `ls`/`cat`/`echo EWOK_OK`/`sysinfo`；基准二进制和 1 MiB fixture 只注入副本。",
        "- 所有原始样本见 `baseline.json`、`raw-results.json`、`bench-results.json` 和串口日志；范围是观测最小值至最大值，不是置信区间。",
        "",
        "## 构建与产物",
        "",
        "| 阶段 | 秒 | 退出码 | 日志 |",
        "|---|---:|---:|---|",
    ]
    for phase in phases:
        lines.append(f"| {phase['phase']} | {phase['elapsed_ns'] / 1e9:.3f} | {phase['exit_status']} | `{phase['log']}` |")
    lines.extend([
        "",
        "| 产物 | 字节 | SHA-256 |",
        "|---|---:|---|",
    ])
    for name, artifact in metadata["artifacts"].items():
        lines.append(f"| `{name}` | {artifact['bytes']} | `{artifact['sha256']}` |")
    impact = metadata["instrumentation_impact"]
    lines.extend([
        "",
        f"插桩镜像相对原始镜像的总字节差为 {impact['image_bytes_delta']}（镜像固定 1 GiB），空闲 block 差为 {impact['filesystem_free_blocks_delta']}；`sysbench` 为 {impact['sysbench_bytes']} 字节，fixture 为 {impact['fixture_bytes']} 字节。内核文件没有因插桩重编译。",
        "",
        "## 原始镜像冷启动与 sysinfo",
        "",
        "| run | login ms | shell ms | 命令重放 ms | mem used | allocable used | kernel mem |",
        "|---:|---:|---:|---:|---:|---:|---:|",
    ])
    for run in raw_runs:
        info = run["sysinfo"]
        lines.append(
            f"| {run['run']} | {run['spawn_to_login_ns'] / 1e6:.3f} | "
            f"{run['spawn_to_shell_ns'] / 1e6:.3f} | {run['command_replay_ns'] / 1e6:.3f} | "
            f"{info.get('used_reported', 'missing')}/{info.get('managed_reported', 'missing')} | "
            f"{info.get('allocable_used_reported', 'missing')} | {info.get('kernel_reported', 'missing')} |"
        )
    for key, label in (("spawn_to_login_ms", "login ms"), ("spawn_to_shell_ms", "shell ms"),
                       ("command_replay_ms", "命令重放 ms"), ("sysinfo_used_mib_reported", "sysinfo used MiB（显示精度）")):
        summary = result["cold_boot"][key]
        lines.append(f"- **{label}**：中位数 {fmt(summary['median'])}，范围 {fmt(summary['min'])}–{fmt(summary['max'])}，原始值 {', '.join(fmt(value) for value in summary['raw'])}。")
    lines.extend([
        "",
        "这里的内存来自原始镜像内既有 `sysinfo`，只有其显示精度。下表的精确字节来自插桩进程，不能当作原始系统 footprint。",
        "",
        "| 插桩采样点 | used bytes 中位数 | used bytes 范围 | managed bytes 中位数 |",
        "|---|---:|---:|---:|",
    ])
    for side in ("before", "after"):
        memory = result["instrumented_memory"][side]
        lines.append(
            f"| {side} | {fmt(memory['used_bytes']['median'])} | "
            f"{fmt(memory['used_bytes']['min'])}–{fmt(memory['used_bytes']['max'])} | "
            f"{fmt(memory['managed_bytes']['median'])} |"
        )
    lines.extend([
        "",
        "## 非 AI 系统路径",
        "",
        f"每项在每次插桩冷启动中测 5 轮，共 {expected_reps} 个原始样本。IPC/元数据/系统调用报告 ns/op（越低越好）；顺序读和 memcpy 报告 MiB/s（越高越好）。",
        "",
        "| 路径 | 主指标中位数 | 观测最小–最大 | n |",
        "|---|---:|---:|---:|",
    ])
    for metric, summary in metric_summaries.items():
        if "throughput_mib_per_second" in summary:
            values = summary["throughput_mib_per_second"]
            unit = "MiB/s"
        else:
            values = summary["ns_per_operation"]
            unit = "ns/op"
        lines.append(
            f"| `{metric}` | {fmt(values['median'])} {unit} | "
            f"{fmt(values['min'])}–{fmt(values['max'])} {unit} | {values['count']} |"
        )
        lines.append(f"  - 原始 {unit}：{', '.join(fmt(value) for value in values['raw'])}")
    lines.extend([
        "",
        "## 口径与边界",
        "",
        "- IPC 是 32 位请求/应答的真实 `ipc_call` 往返，含 proto 初始化、回声校验和服务调度；先做 100 次暖调用。",
        "- VFS 顺序读是暖缓存 `lseek` + 4 KiB `read` + 逐块 `memcmp`，不是块设备冷读；每轮 8 × 1 MiB。",
        "- `stat` 暖缓存查询 `/etc/passwd` 并校验大小、类型和 uid；系统调用直接进 `SYS_GET_PID`，没有误测 libc 缓存的 `getpid()`。",
        "- memcpy 每轮 16 × 1 MiB，计时外做完整目的缓冲区校验；编译沿用系统 `-fno-builtin-memcpy`。",
        "- QEMU/云端数值只用于该固定 host 的功能与相对回归，不代表物理板，也未运行或修改原版推理榜单 harness。",
        "",
        "## 复验",
        "",
        "在已按同一提交解包且含 `.edge-source-commit` 的新源码目录执行：",
        "",
        "```sh",
        f"export SOURCE_DIR={result['source_dir']}-fresh",
        f"export EXPECTED_SOURCE_COMMIT={result['source_commit']}",
        "export ARTIFACT_DIR=/root/ewokos-edge-artifacts/03/reverify-next",
        "RUNS=5 QEMU_MEM=8192 \"$SOURCE_DIR/porting.qemu/bench/run_baseline.sh\"",
        "```",
        "",
        "脚本要求源码没有既有构建产物，并拒绝覆盖完成的基线；复验应换新的空产物目录，以保留本票原始记录。",
        "",
    ])
    if args.mode == "analyze":
        lines[2:2] = ["- **非验收 analyze 输出；status=analyze，不代表 BASELINE_PASS。**", ""]
    (root / "baseline.md").write_text("\n".join(lines), encoding="utf-8")
    if args.mode == "acceptance":
        print(f"SUMMARY_PASS {root / 'baseline.json'}")
    else:
        print(f"SUMMARY_ANALYZE {root / 'baseline.json'}")


if __name__ == "__main__":
    main()
