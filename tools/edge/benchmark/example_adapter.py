#!/usr/bin/env python3
import argparse
import json
from pathlib import Path
import sys


def main():
    parser = argparse.ArgumentParser(description="Deterministic fixture adapter; not a benchmark workload.")
    parser.add_argument("--run-dir", required=True)
    parser.add_argument("--pair", type=int, default=0)
    parser.add_argument("--role", default="measured")
    parser.add_argument("--value", type=float, required=True)
    parser.add_argument("--text", required=True)
    parser.add_argument("--invalid-first", action="store_true")
    args = parser.parse_args()
    run_dir = Path(args.run_dir)
    if args.invalid_first:
        print("fixture invalid input rejected; retrying a valid request", file=sys.stderr)
    value = args.value
    if args.role == "measured":
        value += ((args.pair - 1) % 5 - 2) * 0.1
    output = args.text + "\n"
    (run_dir / "output.txt").write_text(output, encoding="utf-8")
    result = {
        "value": value,
        "output_file": "output.txt",
        "runtime_metadata": {
            "kind": "deterministic_fixture_only",
            "not_a_performance_result": True,
        },
    }
    (run_dir / "result.json").write_text(json.dumps(result, indent=2) + "\n",
                                         encoding="utf-8")
    print("fixture role=%s pair=%d value=%.3f" % (args.role, args.pair, value))


if __name__ == "__main__":
    main()
