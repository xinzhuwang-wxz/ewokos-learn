#!/bin/sh
set -u
TEST_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$TEST_DIR/../../../../../../" && pwd)
TEST_OUT=$(mktemp -d "${TMPDIR:-/tmp}/ewok-umount-error.XXXXXX")
trap 'rm -rf "$TEST_OUT"' EXIT HUP INT TERM
cat > "$TEST_OUT/ewokos_config.h" <<'EOF'
#ifndef EWOKOS_CONFIG_H
#define EWOKOS_CONFIG_H
typedef uint64_t ewokos_addr_t;
#endif
EOF
mkdir -p "$TEST_OUT/sys"
cat > "$TEST_OUT/sys/shm.h" <<'EOF'
#ifndef TEST_SYS_SHM_H
#define TEST_SYS_SHM_H
#include <ewoksys/ipc.h>
int shmget(key_t key, int size, int flag);
void *shmat(int shmid, const void *addr, int flag);
int shmdt(void *p);
int shmctl(int shmid, int cmd, void* buf);
#endif
EOF

CC_BIN=${CC:-cc}
case $(uname -s) in
    Darwin) GC_FLAG=-Wl,-dead_strip ;;
    *) GC_FLAG=-Wl,--gc-sections ;;
esac
"$CC_BIN" -std=c99 -O1 -g -D_POSIX_C_SOURCE=200809L -D_KEY_T \
    -Wall -Wextra -Werror=incompatible-pointer-types \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -ffunction-sections -fdata-sections "$GC_FLAG" -pthread \
    -I"$TEST_OUT" \
    -I"$REPO_DIR/kernel/kernel/include" \
    -I"$REPO_DIR/system/basic/libc/libewoksys/ewoksys/include" \
    "$TEST_DIR/umount_error_test.c" -o "$TEST_OUT/umount_error_test" || exit $?
"$CC_BIN" -std=c99 -O1 -g -D_POSIX_C_SOURCE=200809L -D_KEY_T \
    -Wall -Wextra -Werror=incompatible-pointer-types \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -ffunction-sections -fdata-sections "$GC_FLAG" -pthread \
    -I"$TEST_OUT" \
    -I"$REPO_DIR/kernel/kernel/include" \
    -I"$REPO_DIR/system/basic/libc/libewoksys/ewoksys/include" \
    "$TEST_DIR/vfsd_umount_test.c" -o "$TEST_OUT/vfsd_umount_test" || exit $?

status=0
if [ "$#" -eq 0 ]; then
    set -- flush-failure-retry flush-default-errno namespace-failure-retry ipc-unavailable ramfs-no-hook removed-force-cleanup
fi
for case_name in "$@"; do
    "$TEST_OUT/umount_error_test" "$case_name" || status=1
done
"$TEST_OUT/vfsd_umount_test" || status=1
if [ "$status" -eq 0 ]; then
    echo "UMOUNT113_HOST_PASS cases=$#"
fi
exit "$status"
