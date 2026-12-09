#!/usr/bin/env python3
import argparse
import re
from pathlib import Path


def node(text, name):
    match = re.search(r"(?ms)^\s*" + re.escape(name) + r"\s*\{(.*?)^\s*\};", text)
    return match.group(1) if match else ""


def cells(body, name):
    match = re.search(r"(?m)^\s*" + re.escape(name) + r"\s*=\s*<([^>]*)>", body)
    if not match:
        return None
    return [int(value, 16) for value in match.group(1).split()]


def check_document(label, text, args):
    errors = []

    def require(condition, message):
        if not condition:
            errors.append(f"{label}: {message}")

    memory = cells(node(text, "memory@40000000"), "reg")
    require(memory is not None and len(memory) == 4, "memory@40000000 must have a 64-bit address/size tuple")
    if memory is not None and len(memory) == 4:
        require(memory[0] == 0 and memory[1] == 0x40000000, "unexpected RAM base")
        require((memory[2] << 32 | memory[3]) == args.memory_mib * 1024 * 1024,
                f"expected {args.memory_mib} MiB RAM")

    cpus = []
    for match in re.finditer(r"(?m)^\s*(cpu@([0-9a-f]+))\s*\{\s*$", text):
        name, address = match.group(1), int(match.group(2), 16)
        body = node(text, name)
        require(f'"arm,{args.cpu}"' in body, f"{name} is not {args.cpu}")
        reg = cells(body, "reg")
        require(reg == [address], f"{name} has an inconsistent register")
        cpus.append(address)
    require(sorted(cpus) == list(range(args.cores)), f"expected CPU ids 0..{args.cores - 1}")

    gic = node(text, "intc@8000000")
    require('"arm,gic-v3"' in gic, "GICv3 node is missing")
    require(cells(gic, "#interrupt-cells") == [3], "GIC interrupt cells differ")
    parent = re.search(r"(?m)^\s*interrupt-parent\s*=\s*<0x([0-9a-f]+)>", text)
    phandle = re.search(r"(?m)^\s*phandle\s*=\s*<0x([0-9a-f]+)>", gic)
    require(parent and phandle and int(parent.group(1), 16) == int(phandle.group(1), 16),
            "root interrupt parent does not reference the GIC")
    require("arm,gic-v2m-frame" not in text, "GICv2m frame remains in a GICv3 description")
    require('method = "hvc"' in node(text, "psci"), "PSCI conduit is not HVC")

    uart = node(text, "pl011@9000000")
    require('"arm,pl011' in uart, "PL011 UART is missing")
    require(cells(uart, "reg") == [0, 0x9000000, 0, 0x1000], "PL011 register range differs")
    require(cells(uart, "interrupts") == [0, 1, 4], "PL011 interrupt differs")

    virtio = sorted(int(value, 16) for value in re.findall(r"(?m)^\s*virtio_mmio@([0-9a-f]+)\s*\{\s*$", text))
    require(virtio == [0xa000000 + 0x200 * index for index in range(32)],
            "virtio MMIO addresses/count differ")
    for index, address in enumerate(virtio):
        body = node(text, f"virtio_mmio@{address:x}")
        require(cells(body, "reg") == [0, address, 0, 0x200], f"virtio MMIO {index} register range differs")
        require(cells(body, "interrupts") == [0, 16 + index, 1], f"virtio MMIO {index} interrupt differs")
    return errors


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--reference", required=True)
    parser.add_argument("--actual", required=True)
    parser.add_argument("--cpu", default="cortex-a72")
    parser.add_argument("--cores", type=int, default=4)
    parser.add_argument("--gic", type=int, default=3)
    parser.add_argument("--memory-mib", type=int, default=8192)
    args = parser.parse_args()
    if args.gic != 3:
        parser.error("this reference check supports only the AArch64 GICv3 configuration")
    reference = Path(args.reference).read_text()
    actual = Path(args.actual).read_text()
    errors = check_document("reference", reference, args) + check_document("actual", actual, args)
    for seed in ("rng-seed", "kaslr-seed"):
        if seed in reference:
            errors.append(f"reference contains volatile {seed}")
    for error in errors:
        print(f"ERROR {error}")
    if errors:
        print("DTS38_FAIL")
        return 1
    print(f"DTS38_PASS cpu={args.cpu} cores={args.cores} gic=v3 memory_mib={args.memory_mib} virtio=32")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
