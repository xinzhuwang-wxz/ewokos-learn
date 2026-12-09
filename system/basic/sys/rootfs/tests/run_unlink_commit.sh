#!/bin/sh
set -eu
TEST_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$TEST_DIR/../../../../.." && pwd)
TEST_OUT=$(mktemp -d "${TMPDIR:-/tmp}/ewok-unlink-commit.XXXXXX")
trap 'rm -rf "$TEST_OUT"' EXIT HUP INT TERM
cat > "$TEST_OUT/ewokos_config.h" <<'EOF'
#ifndef EWOKOS_CONFIG_H
#define EWOKOS_CONFIG_H
typedef uint64_t ewokos_addr_t;
#endif
EOF
mkdir -p "$TEST_OUT/ewoksys"
cat > "$TEST_OUT/ewoksys/ipc.h" <<'EOF'
#ifndef IPC_H
#define IPC_H
#include <ewoksys/ewokdef.h>
#endif
EOF

compile_test() {
    "$CC_BIN" -std=c99 -g -O1 -Wall -Wextra -Werror=incompatible-pointer-types \
        -fsanitize=address,undefined -fno-omit-frame-pointer \
        -ffunction-sections -fdata-sections "$GC_FLAG" -pthread \
        -I"$TEST_OUT" \
        -I"$REPO_DIR/kernel/kernel/include" \
        -I"$REPO_DIR/system/basic/libs/ext3/include" \
        -I"$REPO_DIR/system/basic/libs/sd/include" \
        -I"$REPO_DIR/system/basic/libc/libewoksys/ewoksys/include" \
        -I"$REPO_DIR/hardwares/x86/system/libs/bsp/include" \
        "$@" "$TEST_DIR/unlink_commit_test.c"
}

CC_BIN=${CC:-cc}
case $(uname -s) in
    Darwin) GC_FLAG=-Wl,-dead_strip ;;
    *) GC_FLAG=-Wl,--gc-sections ;;
esac
ATAFSD_SOURCE=${ATAFSD_SOURCE:-$REPO_DIR/hardwares/x86/system/drivers/atafsd/atafsd.c}
NVMEFSD_SOURCE=${NVMEFSD_SOURCE:-$REPO_DIR/hardwares/x86/system/drivers/nvmefsd/nvmefsd.c}
SDFSD_SOURCE=${SDFSD_SOURCE:-$TEST_DIR/../sdfsd.c}
compile_test -DPRODUCT_SOURCE="\"$ATAFSD_SOURCE\"" \
    -o "$TEST_OUT/atafsd_unlink_commit_test"
compile_test -DTEST_NVMEFSD -DPRODUCT_SOURCE="\"$NVMEFSD_SOURCE\"" \
    -o "$TEST_OUT/nvmefsd_unlink_commit_test"
compile_test -DTEST_SDFSD -DPRODUCT_SOURCE="\"$SDFSD_SOURCE\"" \
    -o "$TEST_OUT/sdfsd_unlink_commit_test"

status=0
"$TEST_OUT/atafsd_unlink_commit_test" || status=$?
"$TEST_OUT/nvmefsd_unlink_commit_test" || status=$?
"$TEST_OUT/sdfsd_unlink_commit_test" || status=$?
exit "$status"
