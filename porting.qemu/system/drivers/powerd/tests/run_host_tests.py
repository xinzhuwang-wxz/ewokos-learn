#!/usr/bin/env python3
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[5]
POWERD_DIR = ROOT / "porting.qemu/system/drivers/powerd"
BSP_DIR = ROOT / "porting.qemu/kernel/bsp"
ARCH_INCLUDE = ROOT / "porting.qemu/system/libs/arch_virt/include"
CC = os.environ.get("HOST_CC", os.environ.get("CC", "cc"))


def run(command):
    print("+", " ".join(str(part) for part in command), flush=True)
    subprocess.run([str(part) for part in command], check=True)


def main():
    with tempfile.TemporaryDirectory(prefix="ewokos47-host-") as temp:
        temp = Path(temp)
        powerd = temp / "powerd_host_test"
        platform = temp / "platform_ctl_host_test"
        shutdown = temp / "shutdown_host_test"

        common = [CC, "-std=c99", "-D_DEFAULT_SOURCE", "-Wall", "-Wextra", "-Werror"]
        run(common + [
            "-I", POWERD_DIR / "tests/mock",
            "-I", ARCH_INCLUDE,
            POWERD_DIR / "tests/powerd_host_test.c",
            "-o", powerd,
        ])
        run(common + [
            "-DVIRT_PLATFORM_CTL_HOST_TEST",
            "-I", BSP_DIR / "tests/mock",
            "-I", ARCH_INCLUDE,
            BSP_DIR / "tests/platform_ctl_host_test.c",
            "-o", platform,
        ])
        run(common + [
            "-I", POWERD_DIR / "tests/mock",
            POWERD_DIR / "tests/shutdown_host_test.c",
            "-o", shutdown,
        ])
        run([powerd])
        run([platform])
        run([shutdown])
    print("VIRT47_HOST_PASS suites=3")


if __name__ == "__main__":
    main()
