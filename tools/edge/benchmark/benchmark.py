#!/usr/bin/env python3
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shlex
import statistics
import subprocess
import sys


class BenchmarkError(Exception):
    pass


def read_json(path):
    with Path(path).open("r", encoding="utf-8") as handle:
        return json.load(handle)


def write_json(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8") as handle:
        json.dump(value, handle, indent=2, ensure_ascii=False, sort_keys=True)
        handle.write("\n")


def sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def sha256_file(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as handle:
        for block in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def canonical_sha256(value):
    encoded = json.dumps(value, ensure_ascii=False, sort_keys=True,
                         separators=(",", ":")).encode("utf-8")
    return sha256_bytes(encoded)


def require(condition, message):
    if not condition:
        raise BenchmarkError(message)


def require_hash(value, field):
    require(isinstance(value, str) and re.fullmatch(r"[0-9a-f]{64}", value),
            "%s must be a lowercase SHA-256" % field)


def repo_root():
    return Path(__file__).resolve().parents[3]


def validate_adapter(adapter, field):
    require(isinstance(adapter, dict), "%s must be an object" % field)
    command = adapter.get("command")
    require(isinstance(command, list) and command and
            all(isinstance(part, str) and part for part in command),
            "%s.command must be a non-empty string array" % field)
    require_hash(adapter.get("expected_output_sha256"),
                 "%s.expected_output_sha256" % field)


def validate_experiment(config):
    require(config.get("schema_version") == 1, "schema_version must be 1")
    require(isinstance(config.get("experiment_id"), str) and
            re.fullmatch(r"[A-Za-z0-9_.-]+", config["experiment_id"]),
            "experiment_id must contain only letters, digits, dot, underscore or dash")
    require(config.get("platform") in
            ("qemu", "cloud_host", "orin", "adreno", "host", "fixture"),
            "unknown platform")
    require(config.get("evidence_class") in
            ("functional", "host_only", "physical_board", "fixture_only"),
            "unknown evidence_class")
    if config["platform"] in ("orin", "adreno"):
        require(config["evidence_class"] == "physical_board",
                "Orin/Adreno runs must be declared physical_board")
    if config["evidence_class"] == "physical_board":
        require(config["platform"] in ("orin", "adreno"),
                "physical_board evidence requires a named physical platform")
    metric = config.get("metric")
    require(isinstance(metric, dict), "metric must be an object")
    require(isinstance(metric.get("name"), str) and metric["name"],
            "metric.name is required")
    require(isinstance(metric.get("unit"), str) and metric["unit"],
            "metric.unit is required")
    require(metric.get("direction") in ("higher", "lower"),
            "metric.direction must be higher or lower")
    require(isinstance(metric.get("fixed_size", False), bool),
            "metric.fixed_size must be a boolean")
    floor = metric.get("noise_floor_fraction")
    require(isinstance(floor, (int, float)) and not isinstance(floor, bool) and
            math.isfinite(floor) and floor >= 0,
            "metric.noise_floor_fraction must be a finite non-negative number")
    timeout = config.get("timeout_seconds")
    require(isinstance(timeout, (int, float)) and not isinstance(timeout, bool) and
            math.isfinite(timeout) and timeout > 0,
            "timeout_seconds must be positive")
    warmups = config.get("warmups")
    require(isinstance(warmups, int) and not isinstance(warmups, bool) and
            warmups >= 1, "warmups must be a positive integer")
    arms = config.get("arms")
    require(isinstance(arms, dict) and set(arms) == {"A", "B"},
            "arms must contain exactly A and B")
    for name, arm in arms.items():
        validate_adapter(arm, "arms.%s" % name)
    pairs = config.get("pairs")
    require(isinstance(pairs, list) and len(pairs) >= 5,
            "at least five interleaved A/B pairs are required")
    seen = set()
    for index, pair in enumerate(pairs, 1):
        require(isinstance(pair, dict), "pair %d must be an object" % index)
        pair_id = pair.get("id")
        require(isinstance(pair_id, int) and pair_id > 0 and pair_id not in seen,
                "pair ids must be unique positive integers")
        seen.add(pair_id)
        expected_order = ["A", "B"] if index % 2 else ["B", "A"]
        require(pair.get("order") == expected_order,
                "pair %d order must continue strict AB/BA interleaving" % pair_id)
    validate_adapter(config.get("recovery"), "recovery")


def expand_command(command, run_dir, arm, pair_id, role, output_dir):
    values = {
        "run_dir": str(run_dir),
        "arm": arm,
        "pair": str(pair_id if pair_id is not None else 0),
        "role": role,
        "output_dir": str(output_dir),
    }
    try:
        return [part.format(**values) for part in command]
    except (KeyError, ValueError) as exc:
        raise BenchmarkError("invalid command placeholder: %s" % exc)


def median(values):
    return float(statistics.median(values))


def mad(values, center):
    return median([abs(value - center) for value in values])


def summarize(config, runs, recovery):
    metric = config["metric"]
    measured = [run for run in runs if run["role"] == "measured"]
    values = {
        arm: [run["value"] for run in measured if run["arm"] == arm]
        for arm in ("A", "B")
    }
    require(all(values.values()), "each arm needs measured values")
    centers = {arm: median(arm_values) for arm, arm_values in values.items()}
    mads = {arm: mad(arm_values, centers[arm]) for arm, arm_values in values.items()}
    baseline_range = max(values["A"]) - min(values["A"])
    floor = abs(centers["A"]) * metric["noise_floor_fraction"]
    fixed_size = metric.get("fixed_size", False)
    noise = 0.0 if fixed_size else max(baseline_range, 1.4826 * mads["A"], floor)
    delta = centers["B"] - centers["A"]
    improvement = delta if metric["direction"] == "higher" else -delta
    recovery_pass = recovery.get("correctness") == "pass"
    correctness_pass = all(run.get("correctness") == "pass" for run in runs)
    no_regression = improvement >= -noise and recovery_pass and correctness_pass
    retained = improvement > noise and recovery_pass and correctness_pass
    if retained:
        verdict = "improvement_beyond_noise"
    elif not no_regression:
        verdict = "regression_or_guard_failure"
    else:
        verdict = "within_noise_inconclusive"
    if metric["direction"] == "higher":
        ratio = centers["B"] / centers["A"] if centers["A"] else None
    else:
        ratio = centers["A"] / centers["B"] if centers["B"] else None
    pair_effects = []
    for pair in config["pairs"]:
        pair_runs = [run for run in measured if run["pair"] == pair["id"]]
        by_arm = {run["arm"]: run["value"] for run in pair_runs}
        require(set(by_arm) == {"A", "B"}, "pair %d is incomplete" % pair["id"])
        if metric["direction"] == "higher":
            pair_ratio = by_arm["B"] / by_arm["A"]
        else:
            pair_ratio = by_arm["A"] / by_arm["B"]
        pair_effects.append({"id": pair["id"], "order": pair["order"],
                             "A": by_arm["A"], "B": by_arm["B"],
                             "improvement_ratio": pair_ratio - 1.0})
    return {
        "verdict": verdict,
        "samples": {
            arm: {
                "values": values[arm],
                "median": centers[arm],
                "min": min(values[arm]),
                "max": max(values[arm]),
                "mad": mads[arm],
            } for arm in ("A", "B")
        },
        "median_delta_B_minus_A": delta,
        "improvement_in_metric_direction": improvement,
        "improvement_ratio": ratio - 1.0 if ratio is not None else None,
        "baseline_range": baseline_range,
        "noise_band": noise,
        "allowed_regression": noise,
        "noise_formula": "fixed_size: noise_band=0" if fixed_size else "max(max(A)-min(A), 1.4826*MAD(A), abs(median(A))*noise_floor_fraction)",
        "acceptance_formula": "improvement > noise_band; no_regression requires improvement >= -noise_band and all output/recovery guards",
        "pair_effects": pair_effects,
        "correctness_pass": correctness_pass,
        "recovery_pass": recovery_pass,
        "note": "Frozen engineering gate, not a confidence interval or a physical-board claim.",
    }


def execute_one(adapter, config, output_dir, run_dir, arm, pair_id, role):
    run_dir.mkdir(parents=True, exist_ok=False)
    command = expand_command(adapter["command"], run_dir, arm, pair_id, role,
                             output_dir)
    cwd = repo_root() / config.get("working_directory", ".")
    env = os.environ.copy()
    env.update({
        "EWOKOS_BENCH_RUN_DIR": str(run_dir),
        "EWOKOS_BENCH_ARM": arm,
        "EWOKOS_BENCH_PAIR": str(pair_id if pair_id is not None else 0),
        "EWOKOS_BENCH_ROLE": role,
    })
    record = {
        "arm": arm,
        "pair": pair_id,
        "role": role,
        "command": command,
        "cwd": str(cwd),
    }
    write_json(run_dir / "command.json", record)
    try:
        completed = subprocess.run(
            command, cwd=str(cwd), env=env, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, timeout=config["timeout_seconds"],
            check=False)
        (run_dir / "stdout.bin").write_bytes(completed.stdout)
        (run_dir / "stderr.bin").write_bytes(completed.stderr)
        record["returncode"] = completed.returncode
        require(completed.returncode == 0,
                "command exited %d; see %s" % (completed.returncode, run_dir))
    except subprocess.TimeoutExpired as exc:
        (run_dir / "stdout.bin").write_bytes(exc.stdout or b"")
        (run_dir / "stderr.bin").write_bytes(exc.stderr or b"")
        raise BenchmarkError("command timed out; see %s" % run_dir)
    result_path = run_dir / "result.json"
    require(result_path.is_file(), "adapter did not write %s" % result_path)
    result = read_json(result_path)
    output_name = result.get("output_file", "output.txt")
    require(isinstance(output_name, str) and output_name and
            not Path(output_name).is_absolute(),
            "adapter output_file must be relative to run_dir")
    output_path = (run_dir / output_name).resolve()
    require(os.path.commonpath([str(run_dir.resolve()), str(output_path)]) ==
            str(run_dir.resolve()), "adapter output_file escapes run_dir")
    require(output_path.is_file(), "adapter output is missing: %s" % output_path)
    actual_hash = sha256_file(output_path)
    expected_hash = adapter["expected_output_sha256"]
    record.update({
        "output_file": str(output_path),
        "output_sha256": actual_hash,
        "expected_output_sha256": expected_hash,
        "correctness": "pass" if actual_hash == expected_hash else "fail",
    })
    require(actual_hash == expected_hash,
            "output SHA-256 mismatch in %s" % run_dir)
    if role != "recovery":
        value = result.get("value")
        require(isinstance(value, (int, float)) and not isinstance(value, bool) and
                math.isfinite(value) and value > 0,
                "adapter result.value must be a finite positive number")
        record["value"] = float(value)
    for key in ("generated_tokens", "decode_steps", "decode_ms", "prefill_ms",
                "prompt_tokens", "memory_bytes", "runtime_metadata"):
        if key in result:
            record[key] = result[key]
    write_json(run_dir / "observation.json", record)
    return record


def run_experiment(config, output_dir):
    validate_experiment(config)
    output_dir = output_dir.resolve()
    require(not output_dir.exists(), "output directory already exists: %s" % output_dir)
    output_dir.mkdir(parents=True)
    write_json(output_dir / "experiment.json", config)
    runs = []
    recovery = {}
    status = "failed"
    error = None
    try:
        for warmup in range(config["warmups"]):
            for arm in ("A", "B"):
                run_dir = output_dir / ("warmup-%d-%s" % (warmup + 1, arm))
                runs.append(execute_one(config["arms"][arm], config, output_dir,
                                        run_dir, arm, None, "warmup"))
        for pair in config["pairs"]:
            for arm in pair["order"]:
                run_dir = output_dir / ("pair-%02d-%s" % (pair["id"], arm))
                runs.append(execute_one(config["arms"][arm], config, output_dir,
                                        run_dir, arm, pair["id"], "measured"))
        recovery = execute_one(config["recovery"], config, output_dir,
                               output_dir / "recovery", "recovery", None, "recovery")
        status = "completed"
    except BenchmarkError as exc:
        error = str(exc)
    results = {
        "schema_version": 1,
        "experiment_id": config["experiment_id"],
        "platform": config["platform"],
        "evidence_class": config["evidence_class"],
        "config_sha256": canonical_sha256(config),
        "status": status,
        "error": error,
        "runs": runs,
        "recovery": recovery,
    }
    if status == "completed":
        results["analysis"] = summarize(config, runs, recovery)
    write_json(output_dir / "results.json", results)
    if error:
        raise BenchmarkError(error)
    return results


def print_schedule(config):
    validate_experiment(config)
    output_dir = Path("<output-dir>")
    rows = []
    for warmup in range(config["warmups"]):
        for arm in ("A", "B"):
            rows.append(("warmup", arm, None))
    for pair in config["pairs"]:
        for arm in pair["order"]:
            rows.append(("measured", arm, pair["id"]))
    rows.append(("recovery", "recovery", None))
    print("DRY-RUN experiment=%s platform=%s evidence=%s" %
          (config["experiment_id"], config["platform"], config["evidence_class"]))
    print("No command was executed and no result directory was created.")
    for index, (role, arm, pair_id) in enumerate(rows, 1):
        adapter = config["recovery"] if role == "recovery" else config["arms"][arm]
        run_dir = output_dir / ("run-%03d" % index)
        command = expand_command(adapter["command"], run_dir, arm, pair_id, role,
                                 output_dir)
        print("%02d %-8s %-8s pair=%s expected_sha256=%s" %
              (index, role, arm, pair_id if pair_id is not None else "-",
               adapter["expected_output_sha256"]))
        print("   %s" % shlex.join(command))


def audit_matrix(matrix):
    require(matrix.get("schema_version") == 1, "matrix schema_version must be 1")
    rows = matrix.get("historical_results")
    require(isinstance(rows, list) and rows, "historical_results must be non-empty")
    require(matrix.get("historical_only") is True,
            "public values must be explicitly historical_only")
    policy = matrix.get("current_acceptance_policy", {})
    if policy.get("physical_board_required_for_final") is False:
        require(policy.get("historical_values_are_accepted_baseline") is True,
                "non-blocking physical policy must retain historical baselines")
        require(policy.get("cross_carrier_speedup_claims_allowed") is False,
                "cross-carrier speedup claims must remain forbidden")
        print("CURRENT ACCEPTANCE: reuse historical baselines; original/CUDA/TensorRT and physical replay are non-blocking.")
        print("Candidate improvements require comparable same-carrier/configuration data; otherwise report values side by side.")
    for row in rows:
        replay_label = ("HISTORICAL REPLAY NOT REQUIRED" if
                        policy.get("original_and_cuda_tensorrt_rerun_required") is False else
                        "REPLAY BLOCKED")
        for field in ("id", "platform", "model", "workload", "values",
                      "evidence_class", "source", "replay"):
            require(field in row, "%s lacks %s" % (row.get("id", "row"), field))
        require(row["evidence_class"] == "historical_reference",
                "%s is not marked historical_reference" % row["id"])
        require(isinstance(row["values"], dict) and row["values"],
                "%s values must be a non-empty object" % row["id"])
        replay = row["replay"]
        missing = replay.get("missing")
        require(isinstance(missing, list) and missing,
                "%s must retain explicit missing replay fields" % row["id"])
        for runtime, value in row["values"].items():
            status = row.get("value_status", {}).get(runtime, "reported")
            print("%s | %s | %s | %s | %s | value=%s %s | %s | HISTORICAL ONLY" %
                  (row["id"], row["platform"], row["model"], row["workload"],
                   runtime, value, row.get("unit", "tok/s"), status))
            print("  REPLAY BLOCKED missing=%s" % ", ".join(missing))
    for row in matrix.get("system_dimensions", []):
        print("SYSTEM REFERENCE %s | owner=%s | source=%s | not rebuilt by ticket 10" %
              (row["dimension"], row["owner_ticket"], row["source"]))
    print("AUDIT COMPLETE: historical values preserved; no benchmark was executed.")


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Replay guarded interleaved A/B experiments without conflating evidence classes.")
    subparsers = parser.add_subparsers(dest="action", required=True)
    audit = subparsers.add_parser("audit")
    audit.add_argument("--matrix", required=True)
    dry_run = subparsers.add_parser("dry-run")
    dry_run.add_argument("--config", required=True)
    run = subparsers.add_parser("run")
    run.add_argument("--config", required=True)
    run.add_argument("--output-dir", required=True)
    analyze = subparsers.add_parser("analyze")
    analyze.add_argument("--results", required=True)
    args = parser.parse_args(argv)
    try:
        if args.action == "audit":
            audit_matrix(read_json(args.matrix))
            return 0
        if args.action == "dry-run":
            print_schedule(read_json(args.config))
            return 0
        if args.action == "run":
            results = run_experiment(read_json(args.config), Path(args.output_dir))
            write_json(Path(args.output_dir) / "analysis.json", results["analysis"])
            print(json.dumps(results["analysis"], indent=2, ensure_ascii=False,
                             sort_keys=True))
            print("RESULTS %s" % (Path(args.output_dir) / "results.json"))
            return 0 if results["analysis"]["verdict"] != "regression_or_guard_failure" else 3
        results_path = Path(args.results)
        results = read_json(results_path)
        require(results.get("status") == "completed", "results are not completed")
        config = read_json(results_path.parent / "experiment.json")
        analysis = summarize(config, results["runs"], results["recovery"])
        write_json(results_path.parent / "analysis.json", analysis)
        print(json.dumps(analysis, indent=2, ensure_ascii=False, sort_keys=True))
        return 0 if analysis["verdict"] != "regression_or_guard_failure" else 3
    except (BenchmarkError, FileNotFoundError, PermissionError, json.JSONDecodeError,
            OSError) as exc:
        print("ERROR: %s" % exc, file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
