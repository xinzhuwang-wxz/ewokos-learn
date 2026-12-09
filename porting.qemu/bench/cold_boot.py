#!/usr/bin/env python3
import argparse
import datetime
import json
import os
import pty
import re
import select
import subprocess
import sys
import time
from pathlib import Path

PROMPT = b"]:/tmp/home/guest$\x1b[0m "
ANSI = re.compile(rb"\x1b\[[0-?]*[ -/]*[@-~]")


def utc_now():
    return datetime.datetime.now(datetime.timezone.utc).isoformat()


def clean_output(data):
    return ANSI.sub(b"", data).decode("utf-8", "replace")


class SerialSession:
    def __init__(self, source_dir, image, share, memory, timeout):
        self.timeout_ns = timeout * 1_000_000_000
        self.log = bytearray()
        self.buffer = bytearray()
        self.master = None
        self.process = None
        argv = [
            "make", "-C", str(source_dir / "porting.qemu/kernel"), "run-headless",
            f"HOME={share}", "QEMU_RUN_ACCEL=tcg", "QEMU_RUN_CPU=cortex-a72",
            f"QEMU_MEM={memory}", "QEMU_SNAPSHOT=yes", "QEMU_HOSTFWD=",
            f"QEMU_ROOT_IMAGE={image}",
        ]
        self.argv = argv
        self.spawn_started_ns = time.monotonic_ns()
        master, slave = pty.openpty()
        try:
            self.process = subprocess.Popen(
                argv,
                cwd=source_dir,
                stdin=slave,
                stdout=slave,
                stderr=slave,
                close_fds=True,
                start_new_session=True,
                env=dict(os.environ, LC_ALL="C"),
            )
        finally:
            os.close(slave)
        self.master = master
        os.set_blocking(master, False)

    def send(self, data):
        view = memoryview(data)
        while view:
            written = os.write(self.master, view)
            view = view[written:]

    def read_until(self, markers, timeout_ns=None):
        if isinstance(markers, bytes):
            markers = (markers,)
        deadline = time.monotonic_ns() + (timeout_ns or self.timeout_ns)
        while True:
            remaining = deadline - time.monotonic_ns()
            if remaining <= 0:
                raise TimeoutError(f"timed out waiting for {markers!r}")
            ready, _, _ = select.select([self.master], [], [], min(0.1, remaining / 1e9))
            if not ready:
                if self.process.poll() is not None:
                    raise RuntimeError(f"QEMU exited with status {self.process.returncode}")
                continue
            try:
                chunk = os.read(self.master, 65536)
            except BlockingIOError:
                continue
            except OSError as exc:
                if self.process.poll() is not None:
                    raise RuntimeError(f"serial closed with QEMU status {self.process.returncode}") from exc
                raise
            if not chunk:
                raise RuntimeError("serial reached EOF")
            observed_ns = time.monotonic_ns()
            self.log.extend(chunk)
            self.buffer.extend(chunk)
            for marker in markers:
                if marker in self.buffer:
                    output = bytes(self.buffer)
                    self.buffer.clear()
                    return output, observed_ns

    def command(self, command):
        started_ns = time.monotonic_ns()
        self.send(command.encode("utf-8") + b"\r")
        output, finished_ns = self.read_until(PROMPT)
        return {
            "command": command,
            "elapsed_ns": finished_ns - started_ns,
            "output": clean_output(output),
        }

    def close(self):
        if self.master is not None:
            os.close(self.master)
            self.master = None

    def abort(self):
        if self.process is None or self.process.poll() is not None:
            return
        try:
            self.send(b"\x01x")
            self.process.wait(timeout=5)
        except Exception:
            self.process.terminate()
            try:
                self.process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait(timeout=5)


def require(command, *parts):
    missing = [part for part in parts if part not in command["output"]]
    if missing:
        raise AssertionError(f"{command['command']!r} missing {missing!r}")


def run_boot(args, run_number, share):
    session = SerialSession(args.source_dir, args.image, share, args.qemu_mem, args.timeout)
    record = {
        "run": run_number,
        "status": "fail",
        "started_utc": utc_now(),
        "serial_file": f"{args.mode}-{run_number:02d}-serial.txt",
    }
    commands = []
    try:
        _, login_ns = session.read_until((b"login: ", b"password: "))
        if b"password: " in session.log[-32:]:
            raise AssertionError("unexpected password prompt")
        record["spawn_to_login_ns"] = login_ns - session.spawn_started_ns
        session.send(b"guest\r")
        _, shell_ns = session.read_until(PROMPT)
        record["spawn_to_shell_ns"] = shell_ns - session.spawn_started_ns
        replay_started_ns = time.monotonic_ns()

        listing = session.command("ls /")
        require(listing, "bin", "etc")
        commands.append(listing)
        passwd = session.command("cat /etc/passwd")
        require(passwd, "root:0:0:/home/root:/bin/shell:", "guest:1000:1000:/tmp/home/guest:/bin/shell:")
        commands.append(passwd)
        marker = session.command("echo EWOK_OK")
        if not re.search(r"\r?\nEWOK_OK(?=\r?$|\[)", marker["output"], re.MULTILINE):
            raise AssertionError("EWOK_OK was not emitted as guest command output")
        commands.append(marker)
        sysinfo = session.command("sysinfo")
        require(sysinfo, "mem used", "allocable mem", "kernel mem")
        commands.append(sysinfo)

        if args.mode == "bench":
            before = session.command("/bin/sysbench mem")
            require(before, '"metric":"memory"')
            commands.append(before)
            bench = session.command("/bin/sysbench all")
            require(bench, "SYSBENCH_RESULT PASS")
            if "SYSBENCH_FAIL" in bench["output"] or "SYSBENCH_RESULT FAIL" in bench["output"]:
                raise AssertionError("guest benchmark reported failure")
            commands.append(bench)
            after = session.command("/bin/sysbench mem")
            require(after, '"metric":"memory"')
            commands.append(after)

        record["command_replay_ns"] = time.monotonic_ns() - replay_started_ns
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
        record["status"] = "pass"
        record["qemu_exit_status"] = session.process.returncode
    except Exception as exc:
        record["error"] = f"{type(exc).__name__}: {exc}"
        session.abort()
        raise
    finally:
        record["commands"] = commands
        serial_path = args.output_dir / record["serial_file"]
        serial_path.write_bytes(session.log)
        session.close()
    return record


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--source-dir", type=Path, required=True)
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--mode", choices=("raw", "bench"), required=True)
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--qemu-mem", type=int, default=8192)
    parser.add_argument("--timeout", type=int, default=900)
    parser.add_argument("--overwrite", action="store_true")
    args = parser.parse_args()
    args.source_dir = args.source_dir.resolve()
    args.image = args.image.resolve()
    args.output_dir = args.output_dir.resolve()
    if args.runs < 1:
        parser.error("--runs must be positive")
    if not args.image.is_file():
        parser.error(f"missing image: {args.image}")
    args.output_dir.mkdir(parents=True, exist_ok=True)
    result_path = args.output_dir / f"{args.mode}-results.json"
    if result_path.exists() and not args.overwrite:
        parser.error(f"refusing to overwrite {result_path}; use --overwrite")

    results = {
        "schema_version": 1,
        "mode": args.mode,
        "status": "fail",
        "image": str(args.image),
        "source_dir": str(args.source_dir),
        "qemu": {
            "accel": "tcg", "cpu": "cortex-a72", "memory_mib": args.qemu_mem,
            "smp": 4, "snapshot": True, "host_forwarding": False,
        },
        "runs": [],
    }
    for run_number in range(1, args.runs + 1):
        share = args.output_dir / f"share-{args.mode}-{run_number:02d}"
        share.mkdir(exist_ok=True)
        if any(share.iterdir()):
            raise RuntimeError(f"task-specific 9P directory is not empty: {share}")
        print(f"{args.mode} cold boot {run_number}/{args.runs}", flush=True)
        try:
            record = run_boot(args, run_number, share)
        except Exception as exc:
            results["runs"].append({
                "run": run_number,
                "status": "fail",
                "error": f"{type(exc).__name__}: {exc}",
                "serial_file": f"{args.mode}-{run_number:02d}-serial.txt",
            })
            result_path.write_text(json.dumps(results, indent=2, ensure_ascii=False) + "\n")
            raise
        results["runs"].append(record)
        result_path.write_text(json.dumps(results, indent=2, ensure_ascii=False) + "\n")
        print(
            f"{args.mode}-{run_number:02d} PASS "
            f"login_ms={record['spawn_to_login_ns'] / 1e6:.3f} "
            f"shell_ms={record['spawn_to_shell_ns'] / 1e6:.3f}",
            flush=True,
        )
    results["status"] = "pass"
    result_path.write_text(json.dumps(results, indent=2, ensure_ascii=False) + "\n")


if __name__ == "__main__":
    sys.exit(main())
