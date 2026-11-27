#!/usr/bin/env python3
"""Capture the ESP32-S3 console to a file for a fixed duration.

Used by the P1 soak test (P1-T02/T03/T08/T09). The console runs on UART0 at
115200 baud through the on-board CH343 USB-UART bridge.

Examples:

    python tools/serial_capture.py --port COM6 --seconds 1230 --output soak.log
    python tools/serial_capture.py --port COM6 --seconds 30 --output boot.log --reset
"""

import argparse
import sys
import time

import serial


def reset_board(ser: "serial.Serial") -> None:
    """Pulse EN while keeping IO0 high so the chip boots the application."""
    ser.dtr = False  # IO0 high
    ser.rts = True   # EN low -> reset
    time.sleep(0.1)
    ser.rts = False  # EN high -> run
    time.sleep(0.1)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True, help="serial port, e.g. COM6")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--seconds", type=float, required=True,
                        help="capture duration in seconds")
    parser.add_argument("--output", required=True, help="log file path")
    parser.add_argument("--reset", action="store_true",
                        help="reset the board before capturing")
    args = parser.parse_args()

    deadline = time.time() + args.seconds
    total = 0

    with serial.Serial(args.port, args.baud, timeout=0.2) as ser:
        # Leave the board running instead of holding it in reset.
        ser.dtr = False
        ser.rts = False
        if args.reset:
            reset_board(ser)

        with open(args.output, "w", encoding="utf-8", errors="replace") as out:
            while time.time() < deadline:
                data = ser.read(4096)
                if not data:
                    continue
                total += len(data)
                text = data.decode("utf-8", errors="replace")
                out.write(text)
                out.flush()
                # Raw bytes: avoids console encoding errors on UTF-8/crash dumps.
                sys.stdout.buffer.write(data)
                sys.stdout.buffer.flush()

    print(f"\n[capture] {total} bytes written to {args.output}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
