#!/usr/bin/env python3
import argparse
import re
from pathlib import Path

from benchmark import BenchmarkError, repo_root, require

GATES = ("04-performance-integration.md", "06-final.md")


def load_progress(issues):
    progress = {}
    for path in sorted(Path(issues).glob("[0-9]*-*.md")):
        if path.name in GATES:
            continue
        match = re.fullmatch(r"([0-9]+)-.+\.md", path.name)
        require(match is not None, "invalid ticket filename: %s" % path)
        number = int(match.group(1))
        require(number not in progress, "duplicate ticket number %d" % number)
        status = re.search(r"^Progress:\s*(\S+)\s*$", path.read_text(), re.M)
        require(status is not None, "%s lacks Progress" % path)
        progress[number] = status.group(1)
    return progress


def open_blockers(gate, progress):
    text = Path(gate).read_text()
    match = re.search(r"^Blocked by:\s*(.+)$", text, re.M)
    require(match is not None, "%s lacks Blocked by" % gate)
    blocked = [int(value.strip()) for value in match.group(1).split(",")]
    deferred = {
        int(value)
        for line in re.findall(
            r"^Deferred-(?:Physical|Historical|Optimization):\s*(.+)$", text, re.M)
        for value in re.findall(r"\d+", line)
    }
    missing = [number for number in blocked if number not in progress]
    require(not missing, "%s references missing tickets %s" % (gate, missing))
    return [number for number in blocked
            if progress[number] != "done" and number not in deferred]


def audit(issues):
    progress = load_progress(issues)
    return {gate: open_blockers(Path(issues) / gate, progress) for gate in GATES}


def main(argv=None):
    parser = argparse.ArgumentParser(description="Audit every numeric ticket blocking the project gates.")
    parser.add_argument("--issues", type=Path,
                        default=repo_root() / ".scratch/edge/issues")
    args = parser.parse_args(argv)
    try:
        for gate, opened in audit(args.issues).items():
            print("GATE=%s open_applicable_blockers=%d %s" %
                  (gate, len(opened), opened))
        print("GATE_AUDIT_PASS")
        return 0
    except (BenchmarkError, FileNotFoundError, PermissionError, OSError) as exc:
        print("ERROR: %s" % exc)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
