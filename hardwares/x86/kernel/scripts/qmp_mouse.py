#!/usr/bin/env python3
"""Inject relative mouse motion or a left click through QMP input-send-event."""
import json
import socket
import sys
import time


def main():
    sock_path = sys.argv[1]
    dx = int(sys.argv[2]) if len(sys.argv) > 2 else 10
    dy = int(sys.argv[3]) if len(sys.argv) > 3 else 5
    click = len(sys.argv) > 4 and sys.argv[4] == "click"

    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(sock_path)
    f = s.makefile("rw")
    f.readline()
    f.write(json.dumps({"execute": "qmp_capabilities"}) + "\n")
    f.flush()
    f.readline()

    if click:
        events = [
            {"type": "btn", "data": {"button": "left", "down": True}},
            {"type": "btn", "data": {"button": "left", "down": False}},
        ]
    else:
        events = [
            {"type": "rel", "data": {"axis": "x", "value": dx}},
            {"type": "rel", "data": {"axis": "y", "value": dy}},
        ]
    for event in events:
        f.write(json.dumps({"execute": "input-send-event",
                            "arguments": {"events": [event]}}) + "\n")
        f.flush()
        response = f.readline()
        if "error" in response:
            raise RuntimeError(response)
        time.sleep(0.05)
    s.close()


if __name__ == "__main__":
    main()
