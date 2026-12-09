#!/bin/sh
set -eu

SERVER=${1:?usage: run_qwen_host_recovery.sh SERVER MODEL CUBIN_DIR OUT}
MODEL=${2:?usage: run_qwen_host_recovery.sh SERVER MODEL CUBIN_DIR OUT}
CUBIN_DIR=${3:?usage: run_qwen_host_recovery.sh SERVER MODEL CUBIN_DIR OUT}
OUT=${4:?usage: run_qwen_host_recovery.sh SERVER MODEL CUBIN_DIR OUT}
PORT=${PORT:-8093}
MODEL_NAME=${MODEL_NAME:-qwen3-4b}
PROMPT=${PROMPT:-2+2=}
EXPECTED=${EXPECTED:-2 + 2 = 4.}
FINISH_REASON=${FINISH_REASON:-length}
MAX_TOKENS=${MAX_TOKENS:-8}
EXPECTED_COMPLETION_TOKENS=${EXPECTED_COMPLETION_TOKENS:-$MAX_TOKENS}
RESULT_PREFIX=${RESULT_PREFIX:-QWEN_HOST_RECOVERY_PASS}
TOOLS=$(CDPATH= cd -- "$(dirname "$0")" && pwd)

if [ -e "$OUT" ]; then
    echo "output directory already exists: $OUT" >&2
    exit 1
fi
mkdir -p "$OUT"

"$SERVER" "$MODEL" "$CUBIN_DIR" --port "$PORT" >"$OUT/server.log" 2>&1 &
SERVER_PID=$!
cleanup() {
    if kill -0 "$SERVER_PID" 2>/dev/null; then
        kill "$SERVER_PID" 2>/dev/null || true
    fi
    wait "$SERVER_PID" 2>/dev/null || true
}
trap cleanup EXIT HUP INT TERM

i=0
until curl -s --max-time 2 "http://127.0.0.1:$PORT/v1/models" >"$OUT/models.json" 2>/dev/null; do
    i=$((i + 1))
    if [ "$i" -gt 150 ]; then
        cat "$OUT/server.log"
        exit 1
    fi
    sleep 2
done

if [ "$EXPECTED_COMPLETION_TOKENS" -ge 0 ]; then
    python3 "$TOOLS/qwen_host_recovery.py" \
        --base "http://127.0.0.1:$PORT" --out "$OUT" \
        --model-name "$MODEL_NAME" --prompt "$PROMPT" --expected "$EXPECTED" \
        --finish-reason "$FINISH_REASON" --max-tokens "$MAX_TOKENS" \
        --expected-completion-tokens "$EXPECTED_COMPLETION_TOKENS" \
        --result-prefix "$RESULT_PREFIX"
else
    python3 "$TOOLS/qwen_host_recovery.py" \
        --base "http://127.0.0.1:$PORT" --out "$OUT" \
        --model-name "$MODEL_NAME" --prompt "$PROMPT" --expected "$EXPECTED" \
        --finish-reason "$FINISH_REASON" --max-tokens "$MAX_TOKENS" \
        --result-prefix "$RESULT_PREFIX"
fi
sha256sum "$MODEL" \
    "$OUT/request.json" "$OUT/reference.json" "$OUT/invalid.json" \
    "$OUT/recovery.json" "$OUT/reference-content.txt" \
    "$OUT/recovery-content.txt" >"$OUT/sha256.txt"
cleanup
trap - EXIT HUP INT TERM
cat "$OUT/result.txt" "$OUT/sha256.txt"
