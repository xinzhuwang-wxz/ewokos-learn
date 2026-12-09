#!/usr/bin/env python3
import sys


def main():
    if len(sys.argv) != 2:
        return 2
    with open(sys.argv[1], encoding="utf-8", errors="replace") as f:
        lines = f.read().splitlines()

    target = -1
    for i, line in enumerate(lines):
        if "ER_TRANSFER, CC_STALL_ERROR" in line and "c 0x03038001" in line:
            target = i
    if target < 0:
        print("missing target DCI3 STALL", file=sys.stderr)
        return 1

    checks = [
        ("usb_xhci_ep_reset slotid 3, epid 3", "RESET_EP"),
        ("usb_xhci_ep_set_dequeue slotid 3, epid 3", "SET_TR_DEQUEUE"),
        ("ER_TRANSFER, CC_SUCCESS", "EP0_SUCCESS"),
    ]
    found = {}
    for needle, name in checks:
        for i in range(target + 1, len(lines)):
            line = lines[i]
            if needle in line and (name != "EP0_SUCCESS" or "c 0x03018001" in line):
                found[name] = (i, line)
                break
        if name not in found:
            print(f"missing {name} after target STALL", file=sys.stderr)
            return 1

    print(lines[target])
    for name, (_, line) in found.items():
        print(f"{name}: {line}")
    print("TRACE_STALL_CLEAR_OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
