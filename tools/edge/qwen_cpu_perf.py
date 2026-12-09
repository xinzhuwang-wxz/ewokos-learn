#!/usr/bin/env python3
import argparse
import hashlib
import json
import os
import re
import statistics
import subprocess
import time
from pathlib import Path

PROMPT_IDS = "151644,872,198,17,10,17,28,151645,198,151644,77091,198"
RESULT_RE = re.compile(
    r"genids: rc=(?P<rc>-?\d+) prompt=(?P<prompt>\d+) out=(?P<out>\d+) "
    r"load (?P<load_ms>[0-9.]+) ms prefill (?P<prefill_ms>[0-9.]+) ms "
    r"decode (?P<decode_ms>[0-9.]+) ms \((?P<generated_tok_s>[0-9.]+) "
    r"generated tok/s, (?P<decode_steps>\d+) decode steps\)"
)


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def proc_rss(pid):
    try:
        fields = Path(f"/proc/{pid}/status").read_text().splitlines()
    except FileNotFoundError:
        return None
    values = {}
    for name in ("VmRSS", "VmHWM"):
        line = next((line for line in fields if line.startswith(name + ":")), None)
        if line:
            values[name] = int(line.split()[1]) * 1024
    return values


def find_contention(own_pid):
    matches = []
    for entry in Path("/proc").iterdir():
        if not entry.name.isdigit() or int(entry.name) == own_pid:
            continue
        try:
            comm = entry.joinpath("comm").read_text().strip()
        except (FileNotFoundError, ProcessLookupError, PermissionError):
            continue
        if comm.startswith("qemu") or comm.startswith("llm_") or comm in {
            "make", "ninja", "cmake", "cc", "gcc", "clang", "cc1", "cc1plus",
            "g++", "c++", "clang++",
        }:
            matches.append(f"{entry.name}:{comm}")
    return matches


def run_sample(args):
    binary = Path(args.binary).resolve()
    model = Path(args.model).resolve()
    cubin = Path(args.cubin).resolve()
    out = Path(args.out).resolve()
    log = Path(args.log).resolve()
    if out.exists() or log.exists():
        raise SystemExit("refusing to overwrite sample output")
    out.parent.mkdir(parents=True, exist_ok=True)
    command = [
        "taskset", "-c", str(args.cpu), str(binary),
        "--gen-ids", str(model), PROMPT_IDS, "8",
        "--cubin", str(cubin), "--ctx", "2048",
        "--temp", "0", "--top-p", "1", "--top-k", "0", "--seed", "0",
    ]
    env = os.environ.copy()
    for name in ("LLM_Q4F", "KUDA_GEMV_WARPS", "LLM_SPEC", "LLM_SPEC_K", "LLM_SPEC_AB"):
        env.pop(name, None)
    started = time.monotonic()
    with log.open("wb") as stream:
        process = subprocess.Popen(command, stdout=stream, stderr=subprocess.STDOUT, env=env)
        peak_rss = 0
        rss_samples = 0
        contention_observed = set()
        while process.poll() is None:
            values = proc_rss(process.pid)
            if values:
                peak_rss = max(peak_rss, values.get("VmHWM", 0), values.get("VmRSS", 0))
                rss_samples += 1
            contention_observed.update(find_contention(process.pid))
            time.sleep(0.05)
        values = proc_rss(process.pid)
        if values:
            peak_rss = max(peak_rss, values.get("VmHWM", 0), values.get("VmRSS", 0))
            rss_samples += 1
        returncode = process.wait()
    wall_ms = (time.monotonic() - started) * 1000.0
    raw = log.read_text()
    matches = RESULT_RE.findall(raw)
    match = RESULT_RE.search(raw)
    ids_line = next((line for line in raw.splitlines() if line.startswith("ids:")), None)
    ids = ids_line.removeprefix("ids:").strip() if ids_line else None
    if not match or len(matches) != 1 or not ids_line or rss_samples == 0:
        raise SystemExit(f"incomplete benchmark sample; see {log}")
    result = match.groupdict()
    for name in ("load_ms", "prefill_ms", "decode_ms", "generated_tok_s"):
        result[name] = float(result[name])
    for name in ("rc", "prompt", "out", "decode_steps"):
        result[name] = int(result[name])
    result.update({
        "label": args.label,
        "pair": args.pair,
        "repeat": args.repeat,
        "command": command,
        "returncode": returncode,
        "wall_ms": wall_ms,
        "peak_rss_bytes": peak_rss,
        "rss_samples": rss_samples,
        "contention_observed": sorted(contention_observed),
        "prompt_ids": PROMPT_IDS.replace(",", " "),
        "generated_ids": ids,
        "binary_sha256": sha256(binary),
        "cubin_sha256": sha256(cubin),
        "model_path": str(model),
        "model_sha256": args.model_sha256,
        "log": str(log),
        "cpu": args.cpu,
        "backend": "KUDA_SIM sequential CPU, one inference thread",
    })
    out.write_text(json.dumps(result, indent=2, sort_keys=True) + "\n")
    print(json.dumps({name: result[name] for name in (
        "label", "pair", "repeat", "load_ms", "prefill_ms", "decode_ms",
        "generated_tok_s", "peak_rss_bytes", "generated_ids")}, sort_keys=True))
    expected = {
        "rc": 0, "returncode": 0, "prompt": 12, "out": 8, "decode_steps": 7,
        "generated_ids": args.expected_ids,
    }
    for name, value in expected.items():
        if value is not None and result[name] != value:
            raise SystemExit(f"guard failed: {name}: got {result[name]!r}, want {value!r}")
    if contention_observed:
        raise SystemExit(f"guard failed: host contention observed: {sorted(contention_observed)}")


def describe(values):
    ordered = sorted(values)
    median = statistics.median(ordered)
    mad = statistics.median([abs(value - median) for value in ordered])
    return {
        "n": len(ordered),
        "values": ordered,
        "median": median,
        "min": ordered[0],
        "max": ordered[-1],
        "range": ordered[-1] - ordered[0],
        "mad": mad,
        "scaled_mad": 1.4826 * mad,
        "threshold": max(ordered[-1] - ordered[0], 1.4826 * mad, abs(median) * 0.01),
    }


def load_samples(directory):
    paths = sorted(Path(directory).glob("*.json"))
    samples = [json.loads(path.read_text()) for path in paths]
    if not samples:
        raise SystemExit(f"no samples in {directory}")
    for sample, path in zip(samples, paths):
        sample["sample_path"] = str(path)
    return samples


def grouped_stats(samples, metric):
    return {
        label: describe([sample[metric] for sample in samples if sample["label"] == label])
        for label in sorted({sample["label"] for sample in samples})
    }


def pair_samples(samples):
    pairs = {}
    for sample in samples:
        pairs.setdefault(sample["pair"], {})[sample["label"]] = sample
    return [pairs[key] for key in sorted(pairs)]


def noise(args):
    aa = load_samples(args.aa_dir)
    aa_pairs = pair_samples(aa)
    if len(aa_pairs) < 5 or any(set(pair) != {"A", "A2"} for pair in aa_pairs):
        raise SystemExit("A/A requires at least five complete A/A2 pairs")
    metrics = ("generated_tok_s", "decode_ms", "load_ms", "prefill_ms", "peak_rss_bytes")
    report = {"stats": {metric: grouped_stats(aa, metric) for metric in metrics}, "pairs": []}
    for pair in aa_pairs:
        a, a2 = pair["A"], pair["A2"]
        report["pairs"].append({
            "pair": a["pair"], "a": a["sample_path"], "a2": a2["sample_path"],
            "generated_tok_s_a2_over_a": a2["generated_tok_s"] / a["generated_tok_s"],
            "decode_ms_a2_over_a": a2["decode_ms"] / a["decode_ms"],
        })
    output = json.dumps(report, indent=2, sort_keys=True) + "\n"
    if args.out:
        Path(args.out).write_text(output)
    print(output, end="")


def summarize(args):
    aa = load_samples(args.aa_dir)
    ab = load_samples(args.ab_dir)
    aa_pairs = pair_samples(aa)
    ab_pairs = pair_samples(ab)
    if len(aa_pairs) < 5 or any(set(pair) != {"A", "A2"} for pair in aa_pairs):
        raise SystemExit("A/A requires at least five complete A/A2 pairs")
    if len(ab_pairs) < 5 or any(set(pair) != {"A", "B"} for pair in ab_pairs):
        raise SystemExit("A/B requires at least five complete A/B pairs")
    metrics = ("generated_tok_s", "decode_ms", "load_ms", "prefill_ms", "peak_rss_bytes")
    report = {
        "aa": {metric: grouped_stats(aa, metric) for metric in metrics},
        "ab": {metric: grouped_stats(ab, metric) for metric in metrics},
        "aa_pairs": [],
        "ab_pairs": [],
        "decision": {},
    }
    for pair in aa_pairs:
        a, a2 = pair["A"], pair["A2"]
        report["aa_pairs"].append({
            "pair": a["pair"], "a": a["sample_path"], "a2": a2["sample_path"],
            "generated_tok_s_a2_over_a": a2["generated_tok_s"] / a["generated_tok_s"],
            "decode_ms_a2_over_a": a2["decode_ms"] / a["decode_ms"],
        })
    for pair in ab_pairs:
        a, b = pair["A"], pair["B"]
        report["ab_pairs"].append({
            "pair": a["pair"], "a": a["sample_path"], "b": b["sample_path"],
            "generated_tok_s_b_over_a": b["generated_tok_s"] / a["generated_tok_s"],
            "decode_ms_b_over_a": b["decode_ms"] / a["decode_ms"],
        })
    for metric, high_good in (("generated_tok_s", True), ("decode_ms", False)):
        a = report["ab"][metric]["A"]
        b = report["ab"][metric]["B"]
        improvement = b["median"] - a["median"] if high_good else a["median"] - b["median"]
        report["decision"][metric] = {
            "improvement": improvement,
            "improvement_percent_of_a_median": 100.0 * improvement / abs(a["median"]),
            "threshold": a["threshold"],
            "pass": improvement > a["threshold"],
        }
    for metric in ("load_ms", "prefill_ms", "peak_rss_bytes"):
        a = report["ab"][metric]["A"]
        b = report["ab"][metric]["B"]
        aa_stats = report["aa"][metric]
        aa_noise = max(
            max(group["range"] for group in aa_stats.values()),
            max(group["scaled_mad"] for group in aa_stats.values()),
        )
        allowance = max(aa_noise, abs(a["median"]) * 0.01)
        regression = b["median"] - a["median"]
        report["decision"][metric] = {
            "regression": regression,
            "regression_percent_of_a_median": 100.0 * regression / abs(a["median"]) if a["median"] else 0.0,
            "aa_noise": aa_noise,
            "allowance": allowance,
            "pass": regression <= allowance,
        }
    report["decision"]["all_pass"] = all(item["pass"] for item in report["decision"].values())
    output = json.dumps(report, indent=2, sort_keys=True) + "\n"
    if args.out:
        Path(args.out).write_text(output)
    print(output, end="")


def main():
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(dest="mode", required=True)
    run = sub.add_parser("run")
    run.add_argument("--binary", required=True)
    run.add_argument("--model", required=True)
    run.add_argument("--model-sha256", required=True)
    run.add_argument("--cubin", required=True)
    run.add_argument("--out", required=True)
    run.add_argument("--log", required=True)
    run.add_argument("--label", choices=("A", "A2", "B"), required=True)
    run.add_argument("--pair", type=int, required=True)
    run.add_argument("--repeat", type=int, default=1)
    run.add_argument("--cpu", type=int, default=0)
    run.add_argument("--expected-ids")
    noise_parser = sub.add_parser("noise")
    noise_parser.add_argument("--aa-dir", required=True)
    noise_parser.add_argument("--out")
    summary = sub.add_parser("summarize")
    summary.add_argument("--aa-dir", required=True)
    summary.add_argument("--ab-dir", required=True)
    summary.add_argument("--out")
    args = parser.parse_args()
    if args.mode == "run":
        run_sample(args)
    elif args.mode == "noise":
        noise(args)
    else:
        summarize(args)


if __name__ == "__main__":
    main()
