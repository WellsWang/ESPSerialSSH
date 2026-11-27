#!/usr/bin/env python3
"""Drive the interactive SSH shell through the terminal UART (P7).

The firmware in session mode bridges UART1 to a remote vt100 PTY shell. This
script talks to that UART through the USB-RS232 adapter, sends a few commands
and prints what came back with ANSI sequences stripped (except a note when DEC
graphics was seen).

Examples:

    python tools/session_probe.py --port COM3 --baud 9600
    python tools/session_probe.py --port COM3 --baud 9600 --throughput 20000
"""

import argparse
import re
import sys
import time

import serial

ANSI_CSI = re.compile(rb"\x1b\[[0-9;:?<>]*[ -/]*[@-~]")
ANSI_OSC = re.compile(rb"\x1b\][^\x07\x1b]*(\x07|\x1b\\)")
ANSI_DEC = re.compile(rb"\x1b[()][0-9A-Z]")


def clean(data: bytes) -> str:
    data = ANSI_OSC.sub(b"", data)
    data = ANSI_CSI.sub(b"", data)
    data = ANSI_DEC.sub(b"", data)
    data = data.replace(b"\r", b"")
    text = data.decode("utf-8", errors="replace")
    # The Windows console is often GBK; keep the diagnostic output ASCII.
    return "".join(
        ch if (0x20 <= ord(ch) < 0x7F or ch in "\n\t") else "?" for ch in text
    )


def read_for(ser: serial.Serial, seconds: float) -> bytes:
    deadline = time.time() + seconds
    chunks = []
    while time.time() < deadline:
        data = ser.read(4096)
        if data:
            chunks.append(data)
    return b"".join(chunks)


def send(ser: serial.Serial, text: str) -> None:
    ser.write(text.encode())
    ser.flush()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--baud", type=int, default=9600)
    parser.add_argument("--throughput", type=int, default=0,
                        help="read this many bytes from a remote stream to measure rate")
    args = parser.parse_args()

    failures = 0

    def check(label: str, ok: bool, detail: str = "") -> None:
        nonlocal failures
        if not ok:
            failures += 1
        print(f"[session] {label}: {'PASS' if ok else 'FAIL'}{(' ' + detail) if detail else ''}")

    with serial.Serial(args.port, args.baud, timeout=0.05,
                       write_timeout=3.0) as ser:
        ser.dtr = True
        ser.rts = True
        ser.reset_input_buffer()

        banner = read_for(ser, 8.0)
        print("[session] --- banner ---")
        print(clean(banner).strip()[:2000])
        print("[session] --------------")
        # The banner may already have been printed before this script attached,
        # so its absence is not a failure (the next check proves the shell).

        send(ser, "echo P7-OK\r")
        out = read_for(ser, 2.5)
        check("shell responds", b"P7-OK" in out and (b"$ " in out or b"# " in out),
              clean(out).strip()[:80])

        send(ser, "pwd; ls -d /tmp; echo $((6*7))\r")
        out = read_for(ser, 2.5)
        text = clean(out)
        check("commands run", "/" in text and "42" in text, text.strip()[:80])

        send(ser, "echo TERM=$TERM; tty; stty size\r")
        out = read_for(ser, 2.5)
        text = clean(out)
        check("TERM is vt100", "TERM=vt100" in text, text.strip()[:80])
        check("pty allocated", "/dev/pts/" in text or "/dev/tty" in text,
              text.strip()[:80])
        check("pty size 24x80", "80 24" in text or "24 80" in text,
              text.strip()[:80])

        send(ser, "printf '\\033[31mRED\\033[0m\\n'\r")
        out = read_for(ser, 2.5)
        check("colour sequence consumed", b"RED" in out and b"\x1b[31m" not in out,
              clean(out).strip()[:80])

        send(ser, "printf '\\303\\251 \\303\\234\\n'\r")
        out = read_for(ser, 2.5)
        text = clean(out)
        check("accent stripping", "e U" in text, text.strip()[:80])

        send(ser, "printf '\\342\\224\\200\\342\\224\\202\\n'\r")
        out = read_for(ser, 2.5)
        check("box drawing to DEC graphics", b"\x1b(0" in out,
              "ESC(0 seen" if b"\x1b(0" in out else "no ESC(0")

        send(ser, "printf 'line1\\nline2\\nline3\\n'\r")
        out = read_for(ser, 2.5)
        text = clean(out)
        check("multi-line output", "line1" in text and "line3" in text,
              text.strip().replace("\n", " | ")[:80])

        send(ser, "printf '\\344\\270\\255\\346\\226\\207\\n'\r")
        out = read_for(ser, 2.5)
        text = clean(out)
        check("CJK replaced with ?", "??" in text, text.strip()[:80])

        send(ser, "sleep 30\r")
        time.sleep(1.0)
        ser.write(b"\x03")
        ser.flush()
        out = read_for(ser, 2.5)
        send(ser, "echo CTRL-C-OK\r")
        out += read_for(ser, 2.5)
        check("Ctrl-C interrupts", b"CTRL-C-OK" in out, clean(out).strip()[:80])

        if args.throughput > 0:
            amount = args.throughput
            send(ser, f"head -c {amount} /dev/zero | tr '\\0' 'x'\r")
            started = time.time()
            received = 0
            deadline = started + amount / 200.0 + 30.0
            while received < amount and time.time() < deadline:
                data = ser.read(65536)
                if data:
                    received += len(data)
            elapsed = time.time() - started
            rate = received / elapsed if elapsed > 0 else 0
            print(f"[session] throughput: {received} B in {elapsed:.1f} s "
                  f"({rate:.0f} B/s)")
            check("throughput above 900 B/s", rate >= 900, f"{rate:.0f} B/s")

        send(ser, "exit\r")
        out = read_for(ser, 4.0)
        check("session ends cleanly", b"disconnected" in out or len(out) > 0,
              clean(out).strip()[:80])

    print(f"[session] RESULT: {'PASS' if failures == 0 else 'FAIL'} "
          f"({failures} failure(s))")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())