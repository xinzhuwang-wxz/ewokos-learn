#!/bin/zsh
# macOS SD card partition & format script (fast, diskutil-free partitioning)
# MBR layout:
#   1: FAT32 128M bootfs (lowercase volume label)
#   2: ext3 rootfs via mke2fs
# Usage: sudo ./makesd.sh /dev/disk4
set -euo pipefail

fail() {
    echo "ERROR: $*" >&2
    exit 1
}

if [[ $# -ne 1 ]]; then
    echo "Usage: sudo $0 /dev/diskN"
    echo "Example: sudo ./makesd.sh /dev/disk4"
    exit 1
fi
SD_DISK="$1"

if [[ "${SD_DISK}" != /dev/disk<-> || "${SD_DISK}" == /dev/disk0[0-9]* ]]; then
    fail "Target must be a canonical whole-disk path such as /dev/disk4; raw devices, slices, aliases, and leading zeroes are refused."
fi

DISK_NUM="${SD_DISK#/dev/disk}"
DISK_ID="disk${DISK_NUM}"
RDISK="/dev/rdisk${DISK_NUM}"
PART_BOOT="/dev/disk${DISK_NUM}s1"
PART_ROOT="/dev/disk${DISK_NUM}s2"
RPART_BOOT="/dev/rdisk${DISK_NUM}s1"
RPART_ROOT="/dev/rdisk${DISK_NUM}s2"

if [[ "${DISK_NUM}" == "0" ]]; then
    fail "Refuse to operate on disk0 (system disk)."
fi

MKE2FS="${MKE2FS:-/opt/homebrew/opt/e2fsprogs/sbin/mke2fs}"
if ! MKE2FS_BIN="$(command -v "${MKE2FS}")"; then
    fail "mke2fs not found, run: brew install e2fsprogs"
fi

diskutil_field() {
    local info="$1"
    local field="$2"
    local line value

    while IFS= read -r line; do
        line="${line#"${line%%[![:space:]]*}"}"
        if [[ "${line}" == "${field}:"* ]]; then
            value="${line#"${field}:"}"
            value="${value#"${value%%[![:space:]]*}"}"
            value="${value%"${value##*[![:space:]]}"}"
            print -r -- "${value}"
            return 0
        fi
    done <<< "${info}"
    return 1
}

if ! ROOT_INFO="$(diskutil info /)"; then
    fail "Could not identify the system disk containing /."
fi
if ! ROOT_WHOLE="$(diskutil_field "${ROOT_INFO}" "Part of Whole")"; then
    fail "System disk information is missing 'Part of Whole'."
fi
if [[ "${ROOT_WHOLE}" != disk<-> || "${ROOT_WHOLE}" == disk0[0-9]* ]]; then
    fail "System disk information returned an invalid whole-disk identifier: ${ROOT_WHOLE}"
fi

if ! TARGET_INFO="$(diskutil info "${SD_DISK}")"; then
    fail "Could not read target device information for ${SD_DISK}."
fi
if ! TARGET_ID="$(diskutil_field "${TARGET_INFO}" "Device Identifier")" ||
   ! TARGET_NODE="$(diskutil_field "${TARGET_INFO}" "Device Node")" ||
   ! TARGET_WHOLE="$(diskutil_field "${TARGET_INFO}" "Whole")" ||
   ! TARGET_PART="$(diskutil_field "${TARGET_INFO}" "Part of Whole")" ||
   ! TARGET_INTERNAL="$(diskutil_field "${TARGET_INFO}" "Internal")"; then
    fail "Target device information is incomplete for ${SD_DISK}."
fi

if [[ "${TARGET_ID}" != "${DISK_ID}" || "${TARGET_NODE}" != "${SD_DISK}" ]]; then
    fail "Target identity mismatch: requested ${DISK_ID} at ${SD_DISK}, got ${TARGET_ID} at ${TARGET_NODE}."
fi
if [[ "${TARGET_WHOLE}" != "Yes" || "${TARGET_PART}" != "${DISK_ID}" ]]; then
    fail "Target ${SD_DISK} is not reported as a whole disk."
fi
if [[ "${TARGET_INTERNAL}" != "No" ]]; then
    fail "Refuse to operate on internal disk ${SD_DISK}."
fi
if [[ "${ROOT_WHOLE}" == "${DISK_ID}" ]]; then
    fail "Refuse to operate on ${SD_DISK}: it contains the system root filesystem."
fi

verify_partition_node() {
    local node="$1"
    local expected_id="$2"
    local info actual_id actual_node actual_whole actual_part actual_internal
    local attempt

    for attempt in {1..20}; do
        if info="$(diskutil info "${node}")"; then
            if ! actual_id="$(diskutil_field "${info}" "Device Identifier")" ||
               ! actual_node="$(diskutil_field "${info}" "Device Node")" ||
               ! actual_whole="$(diskutil_field "${info}" "Whole")" ||
               ! actual_part="$(diskutil_field "${info}" "Part of Whole")" ||
               ! actual_internal="$(diskutil_field "${info}" "Internal")"; then
                echo "ERROR: Partition device information is incomplete for ${node}." >&2
                return 1
            fi
            if [[ "${actual_id}" != "${expected_id}" ||
                  "${actual_node}" != "${node}" ||
                  "${actual_whole}" != "No" ||
                  "${actual_part}" != "${DISK_ID}" ||
                  "${actual_internal}" != "No" ]]; then
                echo "ERROR: Partition identity mismatch for ${node}." >&2
                return 1
            fi
            return 0
        fi
        if (( attempt < 20 )); then
            if ! sleep 0.5; then
                echo "ERROR: Interrupted while waiting for ${node}." >&2
                return 1
            fi
        fi
    done

    echo "ERROR: ${node} did not appear after writing MBR." >&2
    return 1
}

echo "====================================="
echo "Target SD card: ${SD_DISK}"
echo "Verified identity: ${TARGET_ID}, whole=${TARGET_WHOLE}, internal=${TARGET_INTERNAL}"
echo "System root resides on: /dev/${ROOT_WHOLE}"
echo "WARNING: ALL DATA on this card will be DESTROYED!"
if ! read "ans?Proceed? [y/n]: "; then
    echo ""
    echo "Aborted: no confirmation received."
    exit 1
fi
if [[ "${ans}" != "y" && "${ans}" != "Y" ]]; then
    echo "Aborted by user."
    exit 0
fi

echo "[1] Unmount the disk"
if ! diskutil unmountDisk force "${SD_DISK}"; then
    fail "Could not unmount ${SD_DISK}; no writes were attempted."
fi

echo "[2] Wipe old MBR so the partition table is rebuilt from scratch"
if ! dd if=/dev/zero of="${RDISK}" bs=512 count=1; then
    fail "Failed to clear the MBR on ${RDISK}."
fi

echo "[3] Write MBR partition table with fdisk"
# p1: FAT32(LBA,0x0C) start=2048 size=262144 (=128MiB)
# p2: Linux(0x83)     start=264192 size=rest (blank line => to end of disk)
# Leading 'y' accepts initializing the partition table after the MBR wipe.
if ! fdisk -e "${RDISK}" <<'FDISK'
y
edit 1
0C
n
2048
262144
edit 2
83
n
264192

edit 3
0
edit 4
0
write
quit
FDISK
then
    fail "fdisk failed while writing the MBR on ${RDISK}."
fi

echo "[3.1] Verify partition device nodes and identities"
if ! verify_partition_node "${PART_BOOT}" "${DISK_ID}s1"; then
    exit 1
fi
if ! verify_partition_node "${PART_ROOT}" "${DISK_ID}s2"; then
    exit 1
fi

echo "[4] Format partition1 as FAT32 with lowercase label 'bootfs'"
if ! newfs_msdos -F 32 -v bootfs "${RPART_BOOT}"; then
    fail "FAT32 formatting failed on ${RPART_BOOT}."
fi

echo "[5] Format partition2 as ext3"
if ! "${MKE2FS_BIN}" -F -t ext3 -L rootfs -b 4096 -I 128 "${RPART_ROOT}"; then
    fail "ext3 formatting failed on ${RPART_ROOT}."
fi

echo ""
echo "==== MBR readback ===="
if ! fdisk "${RDISK}"; then
    fail "Could not read back the MBR from ${RDISK}."
fi
echo ""
echo "All operations completed!"
echo ""
echo "==== Important Notes ===="
echo "1. Partition1 bootfs: FAT32 with lowercase volume label 'bootfs'."
echo "2. Partition2 rootfs: ext3. macOS cannot mount ext3 natively."
echo "3. Populate rootfs inside QEMU / real Linux, not under macOS."
