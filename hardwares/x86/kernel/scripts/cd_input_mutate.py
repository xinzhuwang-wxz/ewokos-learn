#!/usr/bin/env python3
import hashlib
import re
import shutil
import struct
import sys
from pathlib import Path

BLOCK = 2048
PVD = 16 * BLOCK
ROOT_DIR = 22 * BLOCK


def directory_record(root, name):
    off = 0
    while root[off]:
        length = root[off]
        name_len = root[off + 32]
        if root[off + 33:off + 33 + name_len] == name:
            return struct.unpack_from("<I", root, off + 2)[0], struct.unpack_from("<I", root, off + 10)[0], off
        off += length
    raise SystemExit(f"missing ISO directory record: {name!r}")


def main():
    if len(sys.argv) != 4:
        raise SystemExit("usage: cd_input_mutate.py SOURCE_ISO DEST_ISO CASE")
    source, dest, case = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3]
    if source.resolve() == dest.resolve():
        raise SystemExit("source and destination must differ")
    shutil.copyfile(source, dest)
    with dest.open("r+b") as f:
        if case == "missing-type":
            f.seek(PVD)
            f.write(b"\0")
        elif case == "bad-id":
            f.seek(PVD + 1)
            f.write(b"CD000")
        elif case == "bad-version":
            f.seek(PVD + 6)
            f.write(b"\2")
        elif case in ("short-read", "corrupt-kernel", "zero-size", "zero-base", "short-dap"):
            with source.open("rb") as src:
                src.seek(ROOT_DIR)
                root = src.read(BLOCK)
            if case == "short-read":
                extent, size, _ = directory_record(root, b"ROOTFS.IMG;1")
                f.truncate(extent * BLOCK + size - BLOCK)
            elif case == "corrupt-kernel":
                extent, _, _ = directory_record(root, b"KERNEL.IMG;1")
                cfg = (Path(__file__).resolve().parent.parent / "boot" / "bootcfg.inc").read_text()
                match = re.search(r"^\.equ KERNEL_ENTRY_OFFSET, (0x[0-9a-f]+)$", cfg, re.MULTILINE)
                if match is None:
                    raise SystemExit("KERNEL_ENTRY_OFFSET missing from bootcfg.inc")
                f.seek(extent * BLOCK + int(match.group(1), 16))
                old = f.read(4)
                if len(old) != 4:
                    raise SystemExit("kernel entry is outside the ISO")
                f.seek(extent * BLOCK + int(match.group(1), 16))
                f.write(bytes(value ^ 0xff for value in old))
            elif case == "zero-size":
                _, _, off = directory_record(root, b"ROOTFS.IMG;1")
                f.seek(ROOT_DIR + off + 10)
                f.write(bytes(8))
            elif case == "zero-base":
                with source.open("rb") as src:
                    src.seek(24 * BLOCK)
                    stage1 = src.read(BLOCK)
                pattern = b"\x66\xc7\x06\x58\x30\x00\x00\x00\x10"
                if stage1.count(pattern) != 1:
                    raise SystemExit("ROOTFS_LOAD bootinfo instruction not found exactly once")
                f.seek(24 * BLOCK)
                f.write(stage1.replace(pattern, pattern[:-4] + bytes(4)))
            else:
                ref = Path(__file__).resolve().parent.parent / "boot" / "cd_short_dap.bin"
                data = ref.read_bytes()
                if len(data) > BLOCK:
                    raise SystemExit("reference DAP carrier exceeds one ISO block")
                f.seek(24 * BLOCK)
                f.write(data.ljust(BLOCK, b"\0"))
        elif case != "valid":
            raise SystemExit(f"unknown case: {case}")
    digest = hashlib.sha256(dest.read_bytes()).hexdigest()
    print(f"CD_INPUT_CASE={case} SIZE={dest.stat().st_size} SHA256={digest}")


if __name__ == "__main__":
    main()
