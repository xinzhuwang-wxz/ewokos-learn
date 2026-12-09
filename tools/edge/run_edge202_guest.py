#!/usr/bin/env python3
import argparse
import hashlib
import json
import os
import platform
import select
import subprocess
import sys
import time
from pathlib import Path

MODEL = "edge202-llama-q4k-q6k.gguf"
INPUT = "1,5,9"
REFERENCE = "177 106 177"


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def revision(source_dir, path=""):
    try:
        return subprocess.check_output(
            ["git", "-C", str(source_dir / path), "rev-parse", "HEAD"], text=True
        ).strip()
    except subprocess.CalledProcessError:
        key = "PROJECTS" if str(path) == "projects" else "MAIN"
        metadata = source_dir / ".edge-source-revisions.txt"
        for line in metadata.read_text().splitlines():
            if line.startswith(key + "="):
                return line.split("=", 1)[1].strip()
        raise


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--source-dir", type=Path, required=True)
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--qemu-mem", type=int, default=8192)
    parser.add_argument("--timeout", type=int, default=900)
    args = parser.parse_args()
    args.source_dir = args.source_dir.resolve()
    args.image = args.image.resolve()
    args.output_dir = args.output_dir.resolve()
    if args.output_dir.exists():
        parser.error(f"refusing to overwrite {args.output_dir}")
    if not args.image.is_file():
        parser.error(f"missing image: {args.image}")
    args.output_dir.mkdir(parents=True)
    share = args.output_dir / "share"
    share.mkdir()
    sys.path.insert(0, str(args.source_dir / "porting.qemu/bench"))
    import cold_boot

    model = args.source_dir / "projects/llm/models" / MODEL
    cubin = args.source_dir / "projects/kuda/cubin/ops.cubin"
    kernel = args.source_dir / "porting.qemu/kernel/kernel8.img"
    record = {
        "schema_version": 1,
        "ticket": 202,
        "status": "fail",
        "started_utc": cold_boot.utc_now(),
        "source_dir": str(args.source_dir),
        "source_revision": revision(args.source_dir),
        "projects_revision": revision(args.source_dir, "projects"),
        "host": platform.platform(),
        "image": str(args.image),
        "image_sha256": sha256(args.image),
        "kernel_sha256": sha256(kernel),
        "model": MODEL,
        "model_sha256": sha256(model),
        "cubin_sha256": sha256(cubin),
        "input": INPUT,
        "input_sha256": hashlib.sha256(INPUT.encode()).hexdigest(),
        "reference_ids": REFERENCE,
        "tolerance": "exact token-id sequence (0 differences)",
        "qemu": {
            "accel": "tcg", "cpu": "cortex-a72", "memory_mib": args.qemu_mem,
            "smp": 4, "snapshot": True, "host_forwarding": False,
        },
        "commands": [],
    }
    session = cold_boot.SerialSession(
        args.source_dir, args.image, share, args.qemu_mem, args.timeout)
    record["argv"] = session.argv
    valid = (
        f"/bin/llm --gen-ids /m.gguf {INPUT} 3 "
        "--cubin /lib/kuda/ops.cubin --ctx 8"
    )

    def command(text):
        result = session.command(text)
        record["commands"].append(result)
        (args.output_dir / "serial.txt").write_bytes(session.log)
        return result

    try:
        session.read_until(b"login: ")
        session.send(b"guest\r")
        session.read_until(cold_boot.PROMPT)
        command("echo EDGE202_COLD_BOOT_OK")

        first = command(valid + "; echo EDGE202_VALID_DONE")
        cold_boot.require(first, "ids: " + REFERENCE, "genids: rc=0", "EDGE202_VALID_DONE")

        invalid = command(
            f"/bin/llm --gen-ids /m.gguf 1,bad,9 3 "
            "--cubin /lib/kuda/ops.cubin --ctx 8; echo EDGE202_INVALID_INPUT_DONE"
        )
        cold_boot.require(invalid, "genids: rc=1 invalid input", "EDGE202_INVALID_INPUT_DONE")

        out_of_range = command(
            f"/bin/llm --gen-ids /m.gguf 1,256,9 3 "
            "--cubin /lib/kuda/ops.cubin --ctx 8; echo EDGE202_RANGE_DONE"
        )
        cold_boot.require(
            out_of_range, "genids: rc=1 token id 256 out of range", "EDGE202_RANGE_DONE")

        bad_model = command(
            "/bin/llm --gen-ids /etc/passwd 1,5,9 3 "
            "--cubin /lib/kuda/ops.cubin --ctx 8; echo EDGE202_INVALID_MODEL_DONE"
        )
        cold_boot.require(
            bad_model, "llm: cannot parse GGUF: /etc/passwd", "genids: rc=1 load failed",
            "EDGE202_INVALID_MODEL_DONE")

        recovery = command(valid + "; echo EDGE202_RECOVERY_DONE")
        cold_boot.require(recovery, "ids: " + REFERENCE, "genids: rc=0", "EDGE202_RECOVERY_DONE")
        first_ids = [line for line in first["output"].splitlines() if line.startswith("ids:")]
        recovery_ids = [
            line for line in recovery["output"].splitlines() if line.startswith("ids:")]
        if first_ids != recovery_ids or first_ids != ["ids: " + REFERENCE]:
            raise AssertionError("valid and recovery token IDs differ")

        session.send(b"exit\r")
        session.read_until(b"login: ")
        session.send(b"\x01x")
        deadline = time.monotonic_ns() + 15_000_000_000
        while session.process.poll() is None:
            if time.monotonic_ns() > deadline:
                raise TimeoutError("QEMU did not exit after Ctrl-A X")
            ready, _, _ = select.select([session.master], [], [], 0.1)
            if ready:
                try:
                    chunk = os.read(session.master, 65536)
                    if chunk:
                        session.log.extend(chunk)
                except OSError:
                    pass
        if session.process.returncode != 0:
            raise RuntimeError(f"QEMU exit status {session.process.returncode}")
        record["qemu_exit_status"] = session.process.returncode
        record["status"] = "pass"
    except Exception as exc:
        record["error"] = f"{type(exc).__name__}: {exc}"
        session.abort()
        raise
    finally:
        (args.output_dir / "serial.txt").write_bytes(session.log)
        record["finished_utc"] = cold_boot.utc_now()
        (args.output_dir / "result.json").write_text(json.dumps(record, indent=2) + "\n")
        session.close()
    print(f"EDGE202_GUEST_PASS output_dir={args.output_dir}")


if __name__ == "__main__":
    main()
