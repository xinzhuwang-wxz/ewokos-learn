#!/bin/sh
set -eu
TEST_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$TEST_DIR/../../../../.." && pwd)
if [ "${FAT32_TEST_OUT:-}" != "" ]; then
    TEST_OUT=$FAT32_TEST_OUT
    [ ! -e "$TEST_OUT" ] || { echo "refusing to overwrite $TEST_OUT" >&2; exit 2; }
    mkdir -p "$TEST_OUT"
else
    TEST_OUT=$(mktemp -d "${TMPDIR:-/tmp}/ewok-fat32-crash.XXXXXX")
    trap 'rm -rf "$TEST_OUT"' EXIT HUP INT TERM
fi
mkdir -p "$TEST_OUT/include/bsp" "$TEST_OUT/include/ewoksys" "$TEST_OUT/cases"
cat > "$TEST_OUT/include/ewokos_config.h" <<'EOF'
#ifndef EWOKOS_CONFIG_H
#define EWOKOS_CONFIG_H
#include <stdint.h>
typedef uintptr_t ewokos_addr_t;
#endif
EOF
cat > "$TEST_OUT/include/ewoksys/ipc.h" <<'EOF'
#ifndef EWOKSYS_IPC_H
#define EWOKSYS_IPC_H
#endif
EOF
cat > "$TEST_OUT/include/host_prototypes.h" <<'EOF'
#include <stdint.h>
#include <sd/partition.h>
int32_t read_partition(void);
int32_t partition_get(uint32_t id, partition_t* p);
EOF
cat > "$TEST_OUT/include/bsp/bsp_sd.h" <<'EOF'
#ifndef BSP_SD_H
#define BSP_SD_H
int bsp_sd_init(void);
#endif
EOF
FLUSH_DEFINE=${FAT32_TEST_FLUSH:-1}
DEFINES=
[ "$FLUSH_DEFINE" = 0 ] || DEFINES=-DFAT32_HOST_TEST_FLUSH
[ "${FAT32_TEST_INSTRUMENT:-0}" = 0 ] || DEFINES="$DEFINES -DFAT32_CRASH_TEST"
"${CC:-cc}" -std=c99 -g -O1 -Wall -Wextra \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -ffunction-sections -fdata-sections $DEFINES \
    -include "$TEST_OUT/include/host_prototypes.h" \
    -I"$TEST_OUT/include" \
    -I"$TEST_DIR/../include" \
    -I"$REPO_DIR/system/basic/libs/sd/include" \
    -I"$REPO_DIR/system/basic/libc/libewoksys/ewoksys/include" \
    -I"$REPO_DIR/kernel/kernel/include" \
    "$TEST_DIR/crash_fat32_test.c" "$TEST_DIR/../src/fat32fs.c" \
    -Wl,-dead_strip -o "$TEST_OUT/crash_fat32_test"
"${CC:-cc}" -std=c99 -Wall -Wextra \
    -include "$TEST_OUT/include/host_prototypes.h" \
    -I"$TEST_OUT/include" \
    -I"$TEST_DIR/../include" \
    -I"$REPO_DIR/system/basic/libs/sd/include" \
    -I"$REPO_DIR/system/basic/libc/libewoksys/ewoksys/include" \
    -I"$REPO_DIR/kernel/kernel/include" \
    -fsyntax-only "$REPO_DIR/system/basic/drivers/sdfat32fsd/fat32fsd.c"
printf 'FAT32_108_SD_DRIVER_SYNTAX_PASS\n'
python3 "$TEST_DIR/fat32_image.py" fixtures "$TEST_OUT/fixtures"
python3 "$TEST_DIR/fat32_image.py" verify "$TEST_OUT/fixtures"
if [ "${CASES:-}" = "" ]; then
    CASES="normal data-write fat-copy1 fat-copy2 metadata-write flush reject-bpb"
    [ "${FAT32_TEST_INSTRUMENT:-0}" = 0 ] || CASES="$CASES hook-error hook-flush-error close-observe"
fi
count=0
for name in $CASES; do
    input="$TEST_OUT/fixtures/valid-mbr.img"
    [ "$name" = reject-bpb ] && input="$TEST_OUT/fixtures/bpb.img"
    output="$TEST_OUT/cases/$name.img"
    python3 - "$input" <<'PY'
import hashlib, sys
print("FAT32_108_HOST_INPUT " + sys.argv[1] + " sha256=" + hashlib.sha256(open(sys.argv[1], "rb").read()).hexdigest())
PY
    "$TEST_OUT/crash_fat32_test" "$input" "$name" "$output"
    if [ "$name" = reject-bpb ]; then
        python3 - "$input" "$output" <<'PY'
import hashlib, sys
read = lambda p: hashlib.sha256(open(p, "rb").read()).hexdigest()
if read(sys.argv[1]) != read(sys.argv[2]):
    raise SystemExit("reject-bpb modified its input")
print("FAT32_108_REJECT_IMAGE_UNCHANGED sha256=" + read(sys.argv[1]))
PY
    else
        python3 "$TEST_DIR/fat32_image.py" check-image "$output"
        python3 "$TEST_DIR/fat32_image.py" extract-anchor "$output" "$TEST_OUT/cases/$name.anchor"
    fi
    count=$((count + 1))
done
printf 'FAT32_108_HOST_CRASH_PASS cases=%s flush_api=%s\n' "$count" "$FLUSH_DEFINE"
