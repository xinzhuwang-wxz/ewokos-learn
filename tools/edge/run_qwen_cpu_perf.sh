#!/bin/sh
set -eu

PHASE=${1:?usage: run_qwen_cpu_perf.sh aa|ab A_BINARY B_BINARY MODEL CUBIN OUT}
A_BINARY=${2:?usage: run_qwen_cpu_perf.sh aa|ab A_BINARY B_BINARY MODEL CUBIN OUT}
B_BINARY=${3:?usage: run_qwen_cpu_perf.sh aa|ab A_BINARY B_BINARY MODEL CUBIN OUT}
MODEL=${4:?usage: run_qwen_cpu_perf.sh aa|ab A_BINARY B_BINARY MODEL CUBIN OUT}
CUBIN=${5:?usage: run_qwen_cpu_perf.sh aa|ab A_BINARY B_BINARY MODEL CUBIN OUT}
OUT=${6:?usage: run_qwen_cpu_perf.sh aa|ab A_BINARY B_BINARY MODEL CUBIN OUT}
EXPECTED_IDS=${EXPECTED_IDS:-17 488 220 17 284 220 19 13}
MODEL_SHA=${MODEL_SHA:-3605803b982cb64aead44f6c1b2ae36e3acdb41d8e46c8a94c6533bc4c67e597}
CPU=${CPU:-0}
TOOLS=$(CDPATH= cd -- "$(dirname "$0")" && pwd)

case $PHASE in
    aa|ab) ;;
    *) echo "phase must be aa or ab" >&2; exit 2 ;;
esac
if [ -e "$OUT" ]; then
    echo "output directory already exists: $OUT" >&2
    exit 2
fi
mkdir -p "$OUT"
printf '%s  %s\n' "$MODEL_SHA" "$MODEL" >"$OUT/model.sha256.expected"
sha256sum -c "$OUT/model.sha256.expected" >"$OUT/model.sha256.check"
sha256sum "$A_BINARY" "$B_BINARY" "$CUBIN" >"$OUT/input-sha256.txt"

pair=1
while [ "$pair" -le 5 ]; do
    if [ "$PHASE" = aa ]; then
        labels="A A2"
    else
        labels="A B"
    fi
    for label in $labels; do
        if [ "$label" = B ]; then
            binary=$B_BINARY
        else
            binary=$A_BINARY
        fi
        name=$(printf 'pair-%02d-%s' "$pair" "$label")
        ps -eo pid=,comm=,args= >"$OUT/$name.ps.before"
        python3 -c '
import sys
bad = []
for line in open(sys.argv[1]):
    fields = line.split(None, 2)
    if len(fields) < 3:
        continue
    comm = fields[1]
    if comm.startswith("qemu") or comm.startswith("llm_") or comm in {
        "make", "ninja", "cmake", "cc", "gcc", "clang", "cc1", "cc1plus",
        "g++", "c++", "clang++"
    }:
        bad.append(line.rstrip())
if bad:
    print("host contention detected:", file=sys.stderr)
    print("\n".join(bad), file=sys.stderr)
    sys.exit(97)
' "$OUT/$name.ps.before"
        {
            date -Is
            uname -a
            taskset -pc $$
            python3 tools/edge/qwen_cpu_perf.py run \
                --binary "$binary" --model "$MODEL" --model-sha256 "$MODEL_SHA" \
                --cubin "$CUBIN" --out "$OUT/$name.json" --log "$OUT/$name.log" \
                --label "$label" --pair "$pair" --cpu "$CPU" \
                --expected-ids "$EXPECTED_IDS"
            date -Is
        } >"$OUT/$name.console" 2>&1
    done
    pair=$((pair + 1))
done
ps -eo pid=,comm=,args= >"$OUT/host.ps.after"
df -h /root/autodl-tmp >"$OUT/host.df.after"
echo "QWEN_CPU_PERF_${PHASE}_COMPLETE pairs=5 samples=10"
