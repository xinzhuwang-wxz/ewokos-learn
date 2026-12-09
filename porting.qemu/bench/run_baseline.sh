#!/bin/bash
set -euo pipefail

BENCH_DIR=$(cd "$(dirname "$0")" && pwd)
SOURCE_DIR=${SOURCE_DIR:-$(cd "$BENCH_DIR/../.." && pwd)}
EXPECTED_SOURCE_COMMIT=${EXPECTED_SOURCE_COMMIT:?set EXPECTED_SOURCE_COMMIT to the archived source commit}
ARTIFACT_DIR=${ARTIFACT_DIR:?set ARTIFACT_DIR to an empty ticket-specific output directory}
RUNS=${RUNS:-5}
QEMU_MEM=${QEMU_MEM:-8192}
BASELINE_MODE=${BASELINE_MODE:-acceptance}
TOOLCHAIN_DIR=${TOOLCHAIN_DIR:-/root/ewokos-edge-tools/xpack-aarch64-none-elf-gcc-14.2.1-1.1}
export PATH="$TOOLCHAIN_DIR/bin:$PATH"

if [[ ! "$RUNS" =~ ^[1-9][0-9]*$ ]]; then
    echo "RUNS must be a positive integer" >&2
    exit 64
fi
case "$BASELINE_MODE" in
    acceptance)
        if ((RUNS < 5)); then
            echo "acceptance mode requires RUNS>=5 for both raw and instrumented boots" >&2
            exit 64
        fi
        SUMMARY_MODE=acceptance
        ;;
    debug)
        SUMMARY_MODE=analyze
        ;;
    *)
        echo "BASELINE_MODE must be acceptance or debug" >&2
        exit 64
        ;;
esac

if [[ ! -f "$SOURCE_DIR/.edge-source-commit" ]] ||
        [[ $(<"$SOURCE_DIR/.edge-source-commit") != "$EXPECTED_SOURCE_COMMIT" ]]; then
    echo "source commit marker does not match $EXPECTED_SOURCE_COMMIT" >&2
    exit 64
fi
if [[ -e "$ARTIFACT_DIR/baseline.json" ]]; then
    echo "refusing to overwrite completed baseline: $ARTIFACT_DIR" >&2
    exit 65
fi
for path in system/build_aarch64 system/root_aarch64.img porting.qemu/kernel/kernel8.img; do
    if [[ -e "$SOURCE_DIR/$path" ]]; then
        echo "source is not fresh: $SOURCE_DIR/$path exists" >&2
        exit 66
    fi
done
mkdir -p "$ARTIFACT_DIR/instrumentation"

{
    echo "UTC_TIME=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "INSTANCE=$(hostname)"
    echo "PRICE=not read; no console login or billing API used"
    echo "SHUTDOWN=left running by ticket assignment"
    uname -a
    nproc
    free -h
    df -h /root
    aarch64-none-elf-gcc --version
    qemu-system-aarch64 --version
    mke2fs -V 2>&1
    expect -v
    make --version
    python3 --version
    echo "KVM=$(test -e /dev/kvm && echo present || echo absent)"
    echo "ACCELERATION=tcg"
    echo "SOURCE_COMMIT=$EXPECTED_SOURCE_COMMIT"
    echo "SOURCE_DIR=$SOURCE_DIR"
    echo "ARTIFACT_DIR=$ARTIFACT_DIR"
    echo "RUNS=$RUNS"
    echo "QEMU_MEM=$QEMU_MEM"
    echo "BASELINE_MODE=$BASELINE_MODE"
} > "$ARTIFACT_DIR/environment.txt"
if [[ -f "$SOURCE_DIR/.edge-source-revisions" ]]; then
    cp "$SOURCE_DIR/.edge-source-revisions" "$ARTIFACT_DIR/source-revisions.txt"
else
    echo "MAIN_COMMIT=$EXPECTED_SOURCE_COMMIT" > "$ARTIFACT_DIR/source-revisions.txt"
fi

mono_ns() {
    python3 -c 'import time; print(time.monotonic_ns())'
}

run_phase() {
    local phase=$1
    local log=$2
    shift 2
    local started ended rc
    started=$(mono_ns)
    set +e
    "$@" > "$ARTIFACT_DIR/$log" 2>&1
    rc=$?
    set -e
    ended=$(mono_ns)
    python3 - "$ARTIFACT_DIR/$log" <<'PY'
from pathlib import Path
import sys
path = Path(sys.argv[1])
lines = path.read_bytes().splitlines()
path.write_bytes(b"\n".join(line.rstrip(b" \t\r") for line in lines).rstrip() + b"\n")
PY
    python3 - "$phase" "$log" "$started" "$ended" "$rc" >> "$ARTIFACT_DIR/build-phases.jsonl" <<'PY'
import json
import sys
phase, log, started, ended, rc = sys.argv[1:]
print(json.dumps({
    "phase": phase, "log": log, "host_monotonic_start_ns": int(started),
    "host_monotonic_end_ns": int(ended), "elapsed_ns": int(ended) - int(started),
    "exit_status": int(rc),
}))
PY
    if [[ $rc -ne 0 ]]; then
        echo "$phase failed with status $rc; see $ARTIFACT_DIR/$log" >&2
        return "$rc"
    fi
}

run_phase rootfs build-rootfs.txt make -C "$SOURCE_DIR/porting.qemu/system" x
run_phase image build-image.txt make -C "$SOURCE_DIR/porting.qemu/system" sd
run_phase kernel build-kernel.txt make -C "$SOURCE_DIR/porting.qemu/kernel" -j"$(nproc)" QEMU_MEM="$QEMU_MEM"
run_phase sysbench build-sysbench.txt make -C "$BENCH_DIR" OUT_DIR="$ARTIFACT_DIR/instrumentation"

RAW_IMAGE="$ARTIFACT_DIR/root-raw.img"
BENCH_IMAGE="$ARTIFACT_DIR/root-bench.img"
cp --reflink=auto --sparse=always "$SOURCE_DIR/porting.qemu/system/root_aarch64.img" "$RAW_IMAGE"
cp "$SOURCE_DIR/porting.qemu/kernel/kernel8.img" "$ARTIFACT_DIR/kernel8.img"
cp "$SOURCE_DIR/porting.qemu/kernel/kernel8.elf" "$ARTIFACT_DIR/kernel8.elf"
python3 "$BENCH_DIR/make_fixture.py" "$ARTIFACT_DIR/instrumentation/edge-bench-1mib.bin"
chmod 755 "$ARTIFACT_DIR/instrumentation/sysbench"
chmod 644 "$ARTIFACT_DIR/instrumentation/edge-bench-1mib.bin"
if e2ls "$RAW_IMAGE:/bin/sysbench" >/dev/null 2>&1 ||
        e2ls "$RAW_IMAGE:/etc/edge-bench-1mib.bin" >/dev/null 2>&1; then
    echo "raw image unexpectedly contains benchmark instrumentation" >&2
    exit 67
fi
cp --reflink=auto --sparse=always "$RAW_IMAGE" "$BENCH_IMAGE"
e2cp -ap -G0 -O0 "$ARTIFACT_DIR/instrumentation/sysbench" "$BENCH_IMAGE:/bin/sysbench"
e2cp -ap -G0 -O0 "$ARTIFACT_DIR/instrumentation/edge-bench-1mib.bin" "$BENCH_IMAGE:/etc/edge-bench-1mib.bin"
e2cp "$BENCH_IMAGE:/bin/sysbench" "$ARTIFACT_DIR/instrumentation/readback-sysbench"
e2cp "$BENCH_IMAGE:/etc/edge-bench-1mib.bin" "$ARTIFACT_DIR/instrumentation/readback-fixture.bin"
cmp "$ARTIFACT_DIR/instrumentation/sysbench" "$ARTIFACT_DIR/instrumentation/readback-sysbench"
cmp "$ARTIFACT_DIR/instrumentation/edge-bench-1mib.bin" "$ARTIFACT_DIR/instrumentation/readback-fixture.bin"
{
    echo "RAW_SYSBENCH=absent"
    echo "RAW_FIXTURE=absent"
    e2ls "$BENCH_IMAGE:/bin/sysbench" | sed -e 's/[[:space:]]*$//'
    e2ls "$BENCH_IMAGE:/etc/edge-bench-1mib.bin" | sed -e 's/[[:space:]]*$//'
    echo "READBACK_CMP=PASS"
} > "$ARTIFACT_DIR/instrumentation-layout.txt"

python3 - "$ARTIFACT_DIR" "$EXPECTED_SOURCE_COMMIT" <<'PY'
import hashlib
import json
import subprocess
import sys
from pathlib import Path

root = Path(sys.argv[1])
records = {"source_commit": sys.argv[2], "artifacts": {}}
text = []
for name in ("root-raw.img", "root-bench.img", "kernel8.img", "kernel8.elf",
             "instrumentation/sysbench", "instrumentation/edge-bench-1mib.bin"):
    path = root / name
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(8 * 1024 * 1024), b""):
            digest.update(chunk)
    record = {"bytes": path.stat().st_size, "sha256": digest.hexdigest()}
    if name.startswith("root-"):
        header = subprocess.run(
            ["dumpe2fs", "-h", str(path)], check=True, text=True,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        ).stdout
        header = "\n".join(line.rstrip() for line in header.splitlines()).rstrip() + "\n"
        (root / f"{name}.filesystem.txt").write_text(header)
        fields = {}
        for line in header.splitlines():
            if line.startswith(("Block count:", "Free blocks:", "Block size:", "Inode count:", "Free inodes:")):
                key, value = line.split(":", 1)
                fields[key] = int(value.strip())
        record["filesystem"] = fields
    records["artifacts"][name] = record
    text.append(f"{name} bytes={record['bytes']} sha256={record['sha256']}")
raw = records["artifacts"]["root-raw.img"]
bench = records["artifacts"]["root-bench.img"]
records["instrumentation_impact"] = {
    "image_bytes_delta": bench["bytes"] - raw["bytes"],
    "filesystem_free_blocks_delta": bench["filesystem"]["Free blocks"] - raw["filesystem"]["Free blocks"],
    "sysbench_bytes": records["artifacts"]["instrumentation/sysbench"]["bytes"],
    "fixture_bytes": records["artifacts"]["instrumentation/edge-bench-1mib.bin"]["bytes"],
    "kernel_unchanged": True,
}
(root / "image-metadata.json").write_text(json.dumps(records, indent=2) + "\n")
(root / "image-metadata.txt").write_text("\n".join(text) + "\n")
PY

python3 "$BENCH_DIR/cold_boot.py" \
    --source-dir "$SOURCE_DIR" --image "$RAW_IMAGE" --output-dir "$ARTIFACT_DIR" \
    --mode raw --runs "$RUNS" --qemu-mem "$QEMU_MEM" \
    > "$ARTIFACT_DIR/raw-driver.txt" 2>&1
python3 "$BENCH_DIR/cold_boot.py" \
    --source-dir "$SOURCE_DIR" --image "$BENCH_IMAGE" --output-dir "$ARTIFACT_DIR" \
    --mode bench --runs "$RUNS" --qemu-mem "$QEMU_MEM" \
    > "$ARTIFACT_DIR/bench-driver.txt" 2>&1
python3 "$BENCH_DIR/summarize_baseline.py" --artifact-dir "$ARTIFACT_DIR" --mode "$SUMMARY_MODE"

if [[ "$BASELINE_MODE" == acceptance ]]; then
    echo "BASELINE_PASS artifact_dir=$ARTIFACT_DIR"
else
    echo "BASELINE_ANALYZE artifact_dir=$ARTIFACT_DIR"
fi
