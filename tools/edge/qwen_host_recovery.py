#!/usr/bin/env python3
import argparse
import json
from pathlib import Path
import urllib.error
import urllib.request


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--base", default="http://127.0.0.1:8093")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--timeout", type=int, default=600)
    parser.add_argument("--model-name", default="qwen3-4b")
    parser.add_argument("--prompt", default="2+2=")
    parser.add_argument("--expected", default="2 + 2 = 4.")
    parser.add_argument("--finish-reason", default="length")
    parser.add_argument("--max-tokens", type=int, default=8)
    parser.add_argument("--expected-completion-tokens", type=int)
    parser.add_argument("--result-prefix", default="QWEN_HOST_RECOVERY_PASS")
    args = parser.parse_args()
    if args.out.exists() and not args.out.is_dir():
        raise SystemExit(f"output path is not a directory: {args.out}")
    for name in ("request.json", "reference.json", "invalid.json", "recovery.json", "result.txt"):
        if args.out.joinpath(name).exists():
            raise SystemExit(f"refusing to overwrite existing result: {args.out / name}")
    args.out.mkdir(parents=True, exist_ok=True)

    body = json.dumps({
        "model": args.model_name,
        "messages": [{"role": "user", "content": args.prompt}],
        "temperature": 0,
        "max_tokens": args.max_tokens,
    }, separators=(",", ":")).encode()
    args.out.joinpath("request.json").write_bytes(body)

    def valid(name):
        request = urllib.request.Request(
            args.base + "/v1/chat/completions",
            data=body,
            headers={"Content-Type": "application/json"},
        )
        with urllib.request.urlopen(request, timeout=args.timeout) as response:
            raw = response.read()
        args.out.joinpath(name + ".json").write_bytes(raw)
        result = json.loads(raw)
        choice = result["choices"][0]
        content = choice["message"]["content"]
        assert content == args.expected, repr(content)
        assert choice["finish_reason"] == args.finish_reason, repr(choice["finish_reason"])
        actual_tokens = result["usage"]["completion_tokens"]
        if args.expected_completion_tokens is not None:
            assert actual_tokens == args.expected_completion_tokens, result["usage"]
        else:
            assert 0 < actual_tokens <= args.max_tokens, result["usage"]
        args.out.joinpath(name + "-content.txt").write_bytes(content.encode())
        return content.encode()

    reference = valid("reference")
    try:
        request = urllib.request.Request(
            args.base + "/v1/chat/completions",
            data=b"{not json",
            headers={"Content-Type": "application/json"},
        )
        urllib.request.urlopen(request, timeout=30)
        raise AssertionError("invalid JSON accepted")
    except urllib.error.HTTPError as error:
        raw = error.read()
        args.out.joinpath("invalid.json").write_bytes(raw)
        assert error.code == 400, error.code
        assert "error" in json.loads(raw)

    recovery = valid("recovery")
    assert recovery == reference, "generated content differs after invalid request"
    recovery_tokens = json.loads(args.out.joinpath("recovery.json").read_text())["usage"]["completion_tokens"]
    result = (
        f"{args.result_prefix} content={args.expected} finish={args.finish_reason} "
        f"completion_tokens={recovery_tokens} invalid_rc=400 recovery_content_byte_identical=true\n"
    )
    args.out.joinpath("result.txt").write_text(result)
    print(result, end="")


if __name__ == "__main__":
    main()
