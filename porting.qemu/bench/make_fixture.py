#!/usr/bin/env python3
import argparse
from pathlib import Path

BLOCK_BYTES = 4096
FIXTURE_BYTES = 1024 * 1024


def fixture_block():
    return bytes((i * 37 + (i >> 3) * 11 + 23) & 0xFF for i in range(BLOCK_BYTES))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    block = fixture_block()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(block * (FIXTURE_BYTES // len(block)))


if __name__ == "__main__":
    main()
