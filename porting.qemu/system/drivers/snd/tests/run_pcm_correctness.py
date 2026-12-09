#!/usr/bin/env python3
import argparse
import hashlib
import json
import os
import pty
import re
import select
import struct
import subprocess
import sys
import time
from pathlib import Path

PROMPT = b"]:/tmp/home/guest$\x1b[0m "
FORMATS = (
    ("s8", 8, "s16"),
    ("u8", -8, "s16"),
    ("s16", 16, "s16"),
    ("s24", 24, "s16"),
    ("s32", 32, "s16"),
)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def sample_value(index, bits, state):
    minimum = -(1 << (bits - 1))
    maximum = (1 << (bits - 1)) - 1
    if index < 8:
        return (minimum, maximum, -1, 0, 1, maximum // 2, minimum // 2, 123)[index], state
    x = state
    x = (x ^ ((x << 13) & 0xFFFFFFFF)) & 0xFFFFFFFF
    x ^= x >> 17
    x = (x ^ ((x << 5) & 0xFFFFFFFF)) & 0xFFFFFFFF
    return minimum + (x % (1 << bits)), x


def scale(value, volume):
    if value < 0:
        return -((-value) * volume // 100)
    return value * volume // 100


def encode(value, bits, unsigned=False):
    if unsigned:
        value += 128
    value &= (1 << bits) - 1
    return value.to_bytes(bits // 8, "little")


def make_pcm(bit_depth, size, volume):
    bits = abs(bit_depth)
    state = 0x39504C4D
    output = bytearray()
    for index in range(size // (bits // 8)):
        value, state = sample_value(index, bits, state)
        output.extend(encode(scale(value, volume), bits, bit_depth == -8))
    return bytes(output)


def float32(value):
    return struct.unpack("f", struct.pack("f", value))[0]


def host_pcm(pcm, bit_depth, mixeng="float"):
    bits = abs(bit_depth)
    maximum = (1 << (bits - 1)) - 1
    minimum = -(1 << (bits - 1))
    input_scale = float32(float32(maximum) - float32(minimum)) / 2.0
    input_scale = float32(input_scale)
    output = bytearray()
    for offset in range(0, len(pcm), bits // 8):
        if bit_depth == -8:
            value = pcm[offset]
            normalized = float32(float32(value - 127) / input_scale)
        else:
            value = int.from_bytes(pcm[offset:offset + bits // 8], "little", signed=True)
            normalized = float32(float32(value) / input_scale)
        if mixeng == "fixed":
            # The non-CoreAudio mixer uses wrapping int64 nominal-volume math.
            if bit_depth == 24:
                mixed = int(float32(normalized * float32(2147483648.0)))
            elif bit_depth == -8:
                mixed = (value - 127) << 24
            else:
                mixed = value << (32 - bits)
            product = (mixed << 32) & 0xFFFFFFFFFFFFFFFF
            if product >= 1 << 63:
                product -= 1 << 64
            mixed = product >> 32
            if mixed >= 0x7FFFFFFF:
                converted = 32767
            elif mixed < -2147483648:
                converted = -32768
            else:
                converted = mixed >> 16
        else:
            if normalized >= 1.0:
                converted = 32767
            elif normalized < -1.0:
                converted = -32768
            else:
                converted = int(float32(normalized * float32(32767.5)))
        output.extend(encode(converted, 16))
    return bytes(output)


class SerialSession:
    def __init__(self, argv, timeout):
        self.timeout = timeout
        self.log = bytearray()
        self.buffer = bytearray()
        self.master, slave = pty.openpty()
        try:
            self.process = subprocess.Popen(
                argv,
                stdin=slave,
                stdout=slave,
                stderr=slave,
                close_fds=True,
                start_new_session=True,
                env=dict(os.environ, LC_ALL="C"),
            )
        finally:
            os.close(slave)
        os.set_blocking(self.master, False)

    def send(self, data):
        view = memoryview(data)
        while view:
            written = os.write(self.master, view)
            view = view[written:]

    def read_until(self, marker, timeout=None):
        deadline = time.monotonic() + (timeout or self.timeout)
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError(f"timed out waiting for {marker!r}")
            ready, _, _ = select.select([self.master], [], [], min(0.1, remaining))
            if not ready:
                if self.process.poll() is not None:
                    raise RuntimeError(f"QEMU exited with status {self.process.returncode}")
                continue
            try:
                chunk = os.read(self.master, 65536)
            except BlockingIOError:
                continue
            if not chunk:
                raise RuntimeError("serial reached EOF")
            self.log.extend(chunk)
            self.buffer.extend(chunk)
            if marker in self.buffer:
                output = bytes(self.buffer)
                self.buffer.clear()
                return output

    def command(self, command):
        self.send(command.encode() + b"\r")
        return self.read_until(PROMPT)

    def finish(self):
        if self.process.poll() is None:
            self.send(b"\x01x")
            self.process.wait(timeout=10)
        os.close(self.master)
        self.master = None

    def abort(self):
        if self.process.poll() is None:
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
        if self.master is not None:
            os.close(self.master)
            self.master = None


def wav_data(path):
    raw = path.read_bytes()
    if len(raw) < 12 or raw[:4] != b"RIFF" or raw[8:12] != b"WAVE":
        raise ValueError("not a RIFF/WAVE file")
    offset = 12
    fmt = None
    data = None
    while offset + 8 <= len(raw):
        chunk_id = raw[offset:offset + 4]
        chunk_size = struct.unpack_from("<I", raw, offset + 4)[0]
        payload = raw[offset + 8:offset + 8 + chunk_size]
        if chunk_id == b"fmt ":
            fmt = {
                "encoding": struct.unpack_from("<H", payload, 0)[0],
                "channels": struct.unpack_from("<H", payload, 2)[0],
                "rate": struct.unpack_from("<I", payload, 4)[0],
                "bits": struct.unpack_from("<H", payload, 14)[0],
            }
        elif chunk_id == b"data":
            data = payload
        offset += 8 + chunk_size + (chunk_size & 1)
    if fmt is None or data is None:
        raise ValueError("WAV fmt/data chunk missing")
    return raw, fmt, data


def qemu_argv(args, case, wav_path):
    return [
        args.qemu,
        "-M", f"virt,highmem=on,gic-version=3,accel={args.accel}",
        "-cpu", args.cpu,
        "-m", str(args.memory),
        "-smp", "4",
        "-serial", "mon:stdio",
        "-nographic",
        "-kernel", str(args.kernel),
        "-drive", f"file={args.image},format=raw,id=blk0,if=none",
        "-device", "virtio-blk-device,drive=blk0",
        "-snapshot",
        "-netdev", "user,id=net0",
        "-device", "virtio-net-device,netdev=net0",
        "-audiodev",
        f"wav,id=audio0,path={wav_path},out.format={case['host_format']},"
        "out.frequency=8000,out.channels=2",
        "-device", "virtio-sound-device,audiodev=audio0,streams=1",
    ]


def run_case(args, case):
    case_dir = args.output_dir / case["name"]
    case_dir.mkdir()
    wav_path = case_dir / "capture.wav"
    serial_path = case_dir / "serial.bin"
    argv = qemu_argv(args, case, wav_path)
    (case_dir / "command.json").write_text(json.dumps(argv, indent=2) + "\n")
    result = dict(case)
    session = None
    try:
        session = SerialSession(argv, args.timeout)
        session.read_until(b"login: ")
        session.send(b"guest\r")
        session.read_until(PROMPT)
        for _ in range(40):
            listing = session.command("ls /dev/sound0")
            if (b"not found!" not in listing and
                    b"no such file or directory" not in listing):
                break
            time.sleep(0.25)
        else:
            raise AssertionError("/dev/sound0 did not appear")
        output = session.command(case["guest_command"])
        normalized = output.replace(b"\r\n", b"\n")
        if f"SNDTEST_PASS {case['mode']}\n".encode() not in normalized:
            raise AssertionError("guest did not report SNDTEST_PASS")
        if case["mode"] == "xrun":
            event = re.search(
                rb"SNDTEST_XRUN before=(\d+) count=(\d+) error=(-?\d+) "
                rb"stream=(-?\d+) avail=(-?\d+)\n", normalized)
            recovery = re.search(
                rb"SNDTEST_XRUN_RECOVERY first=(-?\d+) avail1=(-?\d+) "
                rb"prepare=(-?\d+) second=(-?\d+) avail2=(-?\d+)\n", normalized)
            if event is None or recovery is None:
                raise AssertionError("guest XRUN event/recovery evidence missing")
            before, count, error, stream_id, _ = map(int, event.groups())
            prepare, second = int(recovery.group(3)), int(recovery.group(4))
            if count <= before or error != -32 or stream_id != 0:
                raise AssertionError("no real stream-0 PCM XRUN event observed")
            if prepare != 0 or second != 6144:
                raise AssertionError("PCM re-prepare/start recovery failed")
            result["xrun_event"] = {
                "before": before,
                "count": count,
                "error": error,
                "stream_id": stream_id,
                "prepare": prepare,
                "recovery_bytes": second,
            }
        if args.wav_settle_ms:
            time.sleep(args.wav_settle_ms / 1000)
        session.finish()
        serial_path.write_bytes(session.log)
        session = None
    except Exception as exc:
        result["error"] = f"{type(exc).__name__}: {exc}"
        if session is not None:
            session.abort()
            serial_path.write_bytes(session.log)

    if not serial_path.exists():
        serial_path.write_bytes(b"")
    if "error" not in result:
        try:
            raw, fmt, captured = wav_data(wav_path)
            expected = bytes.fromhex(case["expected_host_hex"])
            unscaled = bytes.fromhex(case["unscaled_host_hex"])
            expected_count = case.get("expected_count", 1)
            match_offsets = []
            search_offset = 0
            while True:
                match_offset = captured.find(expected, search_offset)
                if match_offset < 0:
                    break
                match_offsets.append(match_offset)
                search_offset = match_offset + len(expected)
            match_offset = match_offsets[0] if match_offsets else -1
            result.update({
                "wav_bytes": len(raw),
                "wav_sha256": sha256(raw),
                "capture_data_bytes": len(captured),
                "capture_data_sha256": sha256(captured),
                "wav_format": fmt,
                "match_offset": match_offset,
                "match_offsets": match_offsets,
                "expected_count": expected_count,
                "unscaled_offset": captured.find(unscaled),
                "matched_sha256": sha256(captured[match_offset:match_offset + len(expected)])
                if match_offset >= 0 else None,
            })
            if fmt["channels"] != 2 or fmt["rate"] != 8000:
                result["error"] = f"unexpected WAV format: {fmt}"
            elif len(match_offsets) < expected_count:
                result["error"] = (f"expected PCM sequence count {expected_count}, "
                                   f"found {len(match_offsets)}")
        except Exception as exc:
            result["error"] = f"{type(exc).__name__}: {exc}"
    result["status"] = "fail" if "error" in result else "pass"
    result.pop("expected_host_hex")
    result.pop("unscaled_host_hex")
    (case_dir / "result.json").write_text(json.dumps(result, indent=2, sort_keys=True) + "\n")
    return result


def make_cases(only, mixeng="float"):
    cases = []
    for name, bit_depth, host_format in FORMATS:
        for size in (1536, 6144):
            for volume in (0, 50, 100):
                source = make_pcm(bit_depth, size, 100)
                expected = make_pcm(bit_depth, size, volume)
                case_name = f"{name}-{size}-{volume}"
                cases.append({
                    "name": case_name,
                    "mode": "case",
                    "bit_depth": bit_depth,
                    "size": size,
                    "volume": volume,
                    "host_format": host_format,
                    "mixeng": mixeng,
                    "guest_command": f"/bin/sndtest case {bit_depth} {size} {volume}",
                    "input_sha256": sha256(source),
                    "expected_sha256": sha256(expected),
                    "expected_host_sha256": sha256(host_pcm(expected, bit_depth, mixeng)),
                    "expected_host_hex": host_pcm(expected, bit_depth, mixeng).hex(),
                    "unscaled_host_hex": host_pcm(source, bit_depth, mixeng).hex(),
                })
    for mode, volume in (("invalid", 50), ("xrun", 100), ("ownership", 100)):
        source = make_pcm(16, 1536, 100)
        expected = make_pcm(16, 1536, volume)
        case = {
            "name": mode,
            "mode": mode,
            "bit_depth": 16,
            "size": 1536,
            "volume": volume,
            "host_format": "s16",
            "mixeng": mixeng,
            "guest_command": f"/bin/sndtest {mode}",
            "input_sha256": sha256(source),
            "expected_sha256": sha256(expected),
            "expected_host_sha256": sha256(expected),
            "expected_host_hex": expected.hex(),
            "unscaled_host_hex": source.hex(),
        }
        if mode == "ownership":
            case["expected_count"] = 4
        cases.append(case)
    if only:
        selected = set(only.split(","))
        unknown = selected - {case["name"] for case in cases}
        if unknown:
            raise ValueError(f"unknown cases: {sorted(unknown)}")
        cases = [case for case in cases if case["name"] in selected]
    return cases


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--kernel", type=Path, required=True)
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--memory", type=int, default=8192)
    parser.add_argument("--accel", default="tcg")
    parser.add_argument("--cpu", default="cortex-a72")
    parser.add_argument("--timeout", type=int, default=90)
    parser.add_argument("--mixeng", choices=("float", "fixed"), default="float")
    parser.add_argument("--wav-settle-ms", type=int, default=0)
    parser.add_argument("--only")
    args = parser.parse_args()
    if args.wav_settle_ms < 0:
        parser.error("--wav-settle-ms must be non-negative")
    args.kernel = args.kernel.resolve()
    args.image = args.image.resolve()
    args.output_dir = args.output_dir.resolve()
    args.output_dir.mkdir(parents=True, exist_ok=False)
    cases = make_cases(args.only, args.mixeng)
    contract = [{key: value for key, value in case.items()
                 if key not in ("expected_host_hex", "unscaled_host_hex")} for case in cases]
    (args.output_dir / "contract.json").write_text(json.dumps(contract, indent=2) + "\n")
    results = []
    with (args.output_dir / "results.jsonl").open("a") as stream:
        for case in cases:
            result = run_case(args, case)
            results.append(result)
            stream.write(json.dumps(result, sort_keys=True) + "\n")
            stream.flush()
            print(f"{result['name']}: {result['status']}"
                  + (f" ({result['error']})" if "error" in result else ""), flush=True)
    failures = [result["name"] for result in results if result["status"] == "fail"]
    summary = {
        "status": "pass" if not failures else "fail",
        "cases": len(results),
        "passed": len(results) - len(failures),
        "failed": len(failures),
        "failures": failures,
    }
    (args.output_dir / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    print(json.dumps(summary, sort_keys=True))
    return 0 if not failures else 1


if __name__ == "__main__":
    sys.exit(main())
