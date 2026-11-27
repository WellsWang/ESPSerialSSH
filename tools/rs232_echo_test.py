#!/usr/bin/env python3
"""End-to-end RS-232 echo test through the MAX3232 transceiver.

The ESP32 runs in echo mode (CONFIG_ESPSERIALSSH_UART_SELFTEST=n): every byte
received on UART1 is sent straight back. This script drives the RS-232 side of
the MAX3232 through a USB-RS232 adapter and verifies the echoed bytes.

Examples:

    python tools/rs232_echo_test.py --port COM3 --baud 9600
    python tools/rs232_echo_test.py --port COM3 --baud 115200 --rounds 10
"""

import argparse
import sys
import time

import serial


class XorShift32:
    def __init__(self, seed: int) -> None:
        self.state = seed & 0xFFFFFFFF or 0x9E3779B9

    def next_byte(self) -> int:
        x = self.state
        x ^= (x << 13) & 0xFFFFFFFF
        x ^= x >> 17
        x ^= (x << 5) & 0xFFFFFFFF
        self.state = x & 0xFFFFFFFF
        return self.state & 0xFF


def run_hotplug(args: argparse.Namespace) -> int:
    """P1-T15: keep the link busy, unplug it, plug it back, watch the device."""
    import threading

    stop = threading.Event()
    lock = threading.Lock()
    state = {"sent": 0, "recv": 0, "bad": 0}

    def writer(ser: "serial.Serial") -> None:
        chunk = bytes([args.const]) * 256
        while not stop.is_set():
            try:
                ser.write(chunk)
            except serial.SerialException:
                break
            with lock:
                state["sent"] += len(chunk)

    def reader(ser: "serial.Serial") -> None:
        while not stop.is_set():
            data = ser.read(256)
            if not data:
                continue
            with lock:
                state["recv"] += len(data)
                state["bad"] += sum(1 for b in data if b != args.const)

    def phase(ser: "serial.Serial", name: str, seconds: float) -> tuple:
        with lock:
            recv0 = state["recv"]
            bad0 = state["bad"]
        deadline = time.time() + seconds
        while time.time() < deadline:
            time.sleep(0.1)
        with lock:
            recv1 = state["recv"]
            bad1 = state["bad"]
        moved = recv1 - recv0
        bad = bad1 - bad0
        rate = moved / seconds
        print(f"[hotplug] {name}: {moved} B in {seconds:.0f} s "
              f"({rate:.0f} B/s), wrong bytes {bad}", flush=True)
        return rate, bad

    with serial.Serial(
        port=args.port,
        baudrate=args.baud,
        bytesize=8,
        parity="N",
        stopbits=1,
        timeout=0.2,
        write_timeout=None,
    ) as ser:
        ser.dtr = True
        ser.rts = True
        ser.reset_input_buffer()
        ser.reset_output_buffer()
        time.sleep(0.2)

        print(f"[hotplug] {args.port} @ {args.baud} 8N1, pattern 0x{args.const:02X}",
              flush=True)

        writer_thread = threading.Thread(target=writer, args=(ser,), daemon=True)
        reader_thread = threading.Thread(target=reader, args=(ser,), daemon=True)
        writer_thread.start()
        reader_thread.start()

        try:
            before, before_bad = phase(ser, "baseline (connected)", 8)
            input("[hotplug] 拔掉 RS-232 线（DB9/DB25），然后按 Enter...")
            during, during_bad = phase(ser, "unplugged", 10)
            input("[hotplug] 插回 RS-232 线，然后按 Enter...")
            after, after_bad = phase(ser, "reconnected", 8)
        finally:
            stop.set()
            writer_thread.join(timeout=5.0)
            reader_thread.join(timeout=5.0)

    with lock:
        sent = state["sent"]
        recv = state["recv"]
        bad = state["bad"]

    print()
    print(f"[hotplug] total sent {sent} B, received {recv} B, "
          f"wrong bytes {bad}")
    # Bad bytes during the physical plug/unplug transition are line noise, not
    # a device fault; what matters is that the link is clean once reconnected.
    ok = (before > 500 and during < 100 and after > 500 and after_bad == 0)
    verdict = "PASS" if ok else "FAIL"
    print(f"[hotplug] RESULT: {verdict}")
    print("[hotplug] 设备侧是否崩溃请对照 COM6 控制台的 heartbeat/uptime。")

    if args.report:
        with open(args.report, "w", encoding="utf-8") as handle:
            handle.write(f"P1-T15 hot-plug test\n")
            handle.write(f"port={args.port} baud={args.baud} "
                         f"pattern=0x{args.const:02X}\n")
            handle.write(f"baseline: {before:.0f} B/s, wrong={before_bad}\n")
            handle.write(f"unplugged: {during:.0f} B/s, wrong={during_bad}\n")
            handle.write(f"reconnected: {after:.0f} B/s, wrong={after_bad}\n")
            handle.write(f"total sent={sent} received={recv} wrong={bad}\n")
            handle.write(f"RESULT: {verdict}\n")
        print(f"[hotplug] report written to {args.report}")

    return 0 if ok else 1


def run_stream(args: argparse.Namespace) -> int:
    """Pipelined test: write and read at the same time for `duration` seconds."""
    import threading

    stop = threading.Event()
    results = {}

    def writer(ser: "serial.Serial") -> None:
        rng = XorShift32(args.seed)
        sent = 0
        try:
            while not stop.is_set():
                chunk = bytes(rng.next_byte() for _ in range(256))
                ser.write(chunk)
                sent += len(chunk)
        except serial.SerialException as exc:
            results["write_error"] = str(exc)
        results["sent"] = sent

    def reader(ser: "serial.Serial") -> None:
        rng = XorShift32(args.seed)
        recv = 0
        mismatches = 0
        first = None
        while not stop.is_set():
            data = ser.read(256)
            for byte in data:
                expected = rng.next_byte()
                if byte != expected:
                    mismatches += 1
                    if first is None:
                        first = (recv, expected, byte)
                recv += 1
        results["recv"] = recv
        results["mismatches"] = mismatches
        results["first"] = first

    start = time.time()
    with serial.Serial(
        port=args.port,
        baudrate=args.baud,
        bytesize=8,
        parity="N",
        stopbits=1,
        timeout=0.2,
        write_timeout=2.0,
    ) as ser:
        ser.dtr = True
        ser.rts = True
        ser.reset_input_buffer()
        ser.reset_output_buffer()
        time.sleep(0.2)

        print(f"[rs232] {args.port} @ {args.baud} 8N1, streaming for "
              f"{args.duration:.0f} s", flush=True)

        read_thread = threading.Thread(target=reader, args=(ser,), daemon=True)
        read_thread.start()
        writer_thread = threading.Thread(target=writer, args=(ser,), daemon=True)
        writer_thread.start()

        try:
            time.sleep(args.duration)
        except KeyboardInterrupt:
            print("[rs232] interrupted", flush=True)
        finally:
            stop.set()
            writer_thread.join(timeout=5.0)
            read_thread.join(timeout=5.0)

    elapsed = time.time() - start
    sent = results.get("sent", 0)
    recv = results.get("recv", 0)
    mismatches = results.get("mismatches", 0)

    print()
    print(f"[rs232] sent {sent} B ({sent / elapsed:.0f} B/s), "
          f"received {recv} B ({recv / elapsed:.0f} B/s) in {elapsed:.1f} s")
    print(f"[rs232] mismatches: {mismatches}")
    if results.get("first"):
        idx, expected, got = results["first"]
        print(f"[rs232] first mismatch at byte {idx}: "
              f"expected 0x{expected:02X}, got 0x{got:02X}")
    if results.get("write_error"):
        print(f"[rs232] write error: {results['write_error']}")

    # Bytes still in flight when the timer stops are not errors.
    slack = sent - recv
    ok = mismatches == 0 and recv > 0 and 0 <= slack <= 4096
    print(f"[rs232] in flight at stop: {slack} B")
    print(f"[rs232] RESULT: {'PASS' if ok else 'FAIL'}")
    return 0 if ok else 1


def run(args: argparse.Namespace) -> int:
    if args.hotplug:
        return run_hotplug(args)
    if args.duration:
        return run_stream(args)
    rng = XorShift32(args.seed)
    total_sent = 0
    total_recv = 0
    mismatches = 0
    first_mismatch = None
    start = time.time()

    with serial.Serial(
        port=args.port,
        baudrate=args.baud,
        bytesize=8,
        parity="N",
        stopbits=1,
        timeout=args.timeout,
        write_timeout=args.timeout,
    ) as ser:
        # Many USB-RS232 adapters gate their line driver on DTR/RTS.
        ser.dtr = True
        ser.rts = True
        ser.reset_input_buffer()
        ser.reset_output_buffer()
        time.sleep(0.2)

        print(f"[rs232] {args.port} @ {args.baud} 8N1, "
              f"{args.rounds} round(s) x {args.size} bytes", flush=True)

        for rnd in range(1, args.rounds + 1):
            payload = bytes(rng.next_byte() for _ in range(args.size))
            ser.write(payload)
            ser.flush()
            total_sent += len(payload)

            received = ser.read(len(payload))
            total_recv += len(received)

            if len(received) < len(payload):
                print(f"[rs232] round {rnd}: short echo "
                      f"({len(received)}/{len(payload)} bytes)", flush=True)

            for i, (sent_byte, recv_byte) in enumerate(zip(payload, received)):
                if sent_byte != recv_byte:
                    mismatches += 1
                    if first_mismatch is None:
                        first_mismatch = (rnd, i, sent_byte, recv_byte)

            if len(received) == len(payload) and received == payload:
                print(f"[rs232] round {rnd}: OK ({len(payload)} bytes)", flush=True)
            elif received:
                print(f"[rs232] round {rnd}: MISMATCH", flush=True)

        # Drain anything left over so the next run starts clean.
        extra = ser.read(ser.in_waiting or 1)
        if extra:
            print(f"[rs232] {len(extra)} unexpected trailing byte(s)", flush=True)

    elapsed = time.time() - start
    ok = (mismatches == 0 and total_recv == total_sent and total_sent > 0
          and elapsed > 0)

    print()
    print(f"[rs232] sent {total_sent} B, received {total_recv} B "
          f"in {elapsed:.2f} s ({total_recv / elapsed:.0f} B/s)")
    print(f"[rs232] mismatches: {mismatches}")
    if first_mismatch:
        rnd, idx, sent_byte, recv_byte = first_mismatch
        print(f"[rs232] first mismatch: round {rnd}, byte {idx}, "
              f"sent 0x{sent_byte:02X}, got 0x{recv_byte:02X}")
    print(f"[rs232] RESULT: {'PASS' if ok else 'FAIL'}")
    return 0 if ok else 1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True, help="USB-RS232 port, e.g. COM3")
    parser.add_argument("--baud", type=int, default=9600)
    parser.add_argument("--size", type=int, default=512,
                        help="bytes per round (default 512)")
    parser.add_argument("--rounds", type=int, default=4,
                        help="number of rounds (default 4)")
    parser.add_argument("--timeout", type=float, default=2.0,
                        help="read timeout in seconds (default 2.0)")
    parser.add_argument("--seed", type=lambda v: int(v, 0), default=0xC0FFEE)
    parser.add_argument("--duration", type=float, default=0.0,
                        help="if > 0, run a pipelined stream test for this many seconds")
    parser.add_argument("--hotplug", action="store_true",
                        help="P1-T15: stream a constant pattern, prompt to unplug/replug")
    parser.add_argument("--const", type=lambda v: int(v, 0), default=0x55,
                        help="constant byte used by --hotplug (default 0x55)")
    parser.add_argument("--report", default=None,
                        help="write a summary file for --hotplug")
    args = parser.parse_args()

    try:
        return run(args)
    except serial.SerialException as exc:
        print(f"[rs232] serial error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
