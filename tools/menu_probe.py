#!/usr/bin/env python3
"""Drive the ESPSerialSSH text menu over a real RS-232 link.

The firmware redraws the whole 80x24 screen on every key press, so this script
only needs a small VT100 subset to reconstruct what the terminal shows:
CUP, ED, EL, SGR 7/27 and plain characters.

Usage:
    python tools/menu_probe.py --port COM3 --tour
    python tools/menu_probe.py --port COM3 --save-name VT100-GW
"""

import argparse
import time

import serial

ROWS = 24
COLS = 80

KEYS = {
    "UP": b"\x1b[A",
    "DOWN": b"\x1b[B",
    "RIGHT": b"\x1b[C",
    "LEFT": b"\x1b[D",
    "ENTER": b"\r",
    "ESC": b"\x1b",
    "BACKSPACE": b"\x7f",
    "CTRL_L": b"\x0c",
}


class Screen:
    def __init__(self) -> None:
        self.text = [[" "] * COLS for _ in range(ROWS)]
        self.row = 0
        self.col = 0
        self.inverse = False
        self.state = 0
        self.params = ""

    def _put(self, ch: str) -> None:
        if 0 <= self.row < ROWS and 0 <= self.col < COLS:
            self.text[self.row][self.col] = ch
        self.col += 1
        if self.col >= COLS:
            self.col = COLS - 1

    def _csi(self, final: str, params: str) -> None:
        numbers = []
        for part in params.split(";"):
            if part.isdigit():
                numbers.append(int(part))

        if final == "H":
            self.row = (numbers[0] - 1) if numbers else 0
            self.col = (numbers[1] - 1) if len(numbers) > 1 else 0
        elif final == "J":
            if not numbers or numbers[0] == 2:
                self.text = [[" "] * COLS for _ in range(ROWS)]
                self.row = 0
                self.col = 0
        elif final == "K":
            for c in range(self.col, COLS):
                self.text[self.row][c] = " "
        elif final == "m":
            code = numbers[0] if numbers else 0
            if code == 7:
                self.inverse = True
            elif code in (0, 27):
                self.inverse = False

    def feed(self, data: bytes) -> None:
        for byte in data:
            ch = chr(byte)
            if self.state == 0:
                if ch == "\x1b":
                    self.state = 1
                elif ch == "\r":
                    self.col = 0
                elif ch == "\n":
                    self.row = min(self.row + 1, ROWS - 1)
                elif ch == "\b":
                    self.col = max(self.col - 1, 0)
                elif 0x20 <= byte <= 0x7E:
                    self._put(ch)
            elif self.state == 1:
                if ch == "[":
                    self.state = 2
                    self.params = ""
                else:
                    self.state = 0
            elif self.state == 2:
                if ch.isalpha() or ch in "@`":
                    self._csi(ch, self.params)
                    self.state = 0
                else:
                    self.params += ch

    def dump(self) -> str:
        lines = ["".join(row).rstrip() for row in self.text]
        while lines and not lines[-1]:
            lines.pop()
        return "\n".join("|" + line for line in lines)


def read_quiet(ser: serial.Serial, screen: Screen, quiet: float = 0.6,
               limit: float = 8.0) -> int:
    # A full-screen redraw at 9600 baud takes about 2.5 s to drain, so the
    # budget has to be much larger than the transfer time. Returns the number
    # of bytes received, which is the interesting number for partial refresh.
    deadline = time.time() + limit
    last = time.time()
    total = 0
    while time.time() < deadline:
        data = ser.read(4096)
        if data:
            total += len(data)
            screen.feed(data)
            last = time.time()
        elif time.time() - last > quiet:
            break
    return total


def send(ser: serial.Serial, name: str) -> None:
    payload = KEYS.get(name, name.encode())
    ser.write(payload)
    ser.flush()


def show(title: str, screen: Screen) -> None:
    print(f"\n===== {title} =====")
    print(screen.dump())
    print()


def tour(ser: serial.Serial, screen: Screen) -> None:
    # Ctrl+L forces a full repaint, so the probe can rebuild the screen even if
    # it connected after the menu was already drawn. The firmware normally only
    # sends the rows that changed.
    read_quiet(ser, screen)
    send(ser, "CTRL_L")
    full_bytes = read_quiet(ser, screen)
    show("main menu", screen)
    print(f"[probe] full repaint: {full_bytes} bytes")

    send(ser, "DOWN")
    move_bytes = read_quiet(ser, screen)
    print(f"[probe] one selection move: {move_bytes} bytes")
    show("main menu after one DOWN", screen)
    send(ser, "UP")
    read_quiet(ser, screen)

    for label, page_key in (("Network", "1"), ("SSH", "2"), ("Serial", "3")):
        send(ser, page_key)
        send(ser, "ENTER")
        read_quiet(ser, screen)
        show(label, screen)
        if label == "Serial":
            # P3-T11: changing the baud rate must announce a reboot.
            send(ser, "ENTER")
            read_quiet(ser, screen)
            show("Serial: baud changed", screen)
            send(ser, "LEFT")
            read_quiet(ser, screen)
        send(ser, "ESC")
        read_quiet(ser, screen)

    for label, page_key in (("System", "4"), ("Diagnostics", "5")):
        send(ser, page_key)
        send(ser, "ENTER")
        read_quiet(ser, screen)
        show(label, screen)
        send(ser, "ESC")
        read_quiet(ser, screen)

    send(ser, "6")          # Logs
    send(ser, "ENTER")
    read_quiet(ser, screen)
    show("Logs", screen)
    send(ser, "ESC")
    read_quiet(ser, screen)


def save_name(ser: serial.Serial, screen: Screen, name: str) -> None:
    send(ser, "CTRL_L")
    read_quiet(ser, screen)
    send(ser, "4")          # System
    send(ser, "ENTER")
    read_quiet(ser, screen)
    send(ser, "1")          # Device name
    send(ser, "ENTER")
    read_quiet(ser, screen)

    for _ in range(40):     # clear the old value
        send(ser, "BACKSPACE")
    read_quiet(ser, screen, limit=25.0)

    for ch in name:
        send(ser, ch)
    read_quiet(ser, screen, limit=15.0)
    show("editing device name", screen)

    send(ser, "ENTER")
    read_quiet(ser, screen)
    send(ser, "ESC")
    read_quiet(ser, screen)
    send(ser, "7")          # Save & exit
    send(ser, "ENTER")
    read_quiet(ser, screen)
    show("save confirmation", screen)

    send(ser, "y")
    read_quiet(ser, screen)
    show("after save", screen)


def read_until_gone(ser: serial.Serial, screen: Screen, needle: str,
                    timeout: float = 30.0) -> bool:
    """Read until `needle` no longer appears on screen (e.g. 'Scanning')."""
    deadline = time.time() + timeout
    while time.time() < deadline:
        data = ser.read(4096)
        if data:
            screen.feed(data)
            continue
        text = "\n".join("".join(row) for row in screen.text)
        if needle not in text:
            time.sleep(0.3)
            tail = ser.read(8192)
            if tail:
                screen.feed(tail)
            return True
        time.sleep(0.1)
    return False


def scan(ser: serial.Serial, screen: Screen) -> None:
    send(ser, "CTRL_L")
    read_quiet(ser, screen)
    send(ser, "1")          # Network
    send(ser, "ENTER")
    read_quiet(ser, screen)

    # "Scan networks" is item 11, so walk down to it.
    for _ in range(10):
        send(ser, "DOWN")
    read_quiet(ser, screen)
    send(ser, "ENTER")

    # A scan quiets down for several seconds, so a plain quiet-window read
    # would return while the screen still says "Scanning".
    if not read_until_gone(ser, screen, "Scanning", timeout=30.0):
        print("[probe] scan did not finish within 30 s")
    show("scan results", screen)

    send(ser, "ESC")
    read_quiet(ser, screen)
    send(ser, "ESC")
    read_quiet(ser, screen)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--baud", type=int, default=9600)
    parser.add_argument("--tour", action="store_true", help="screenshot every page")
    parser.add_argument("--save-name", default=None,
                        help="rename the device through the menu and save")
    parser.add_argument("--scan", action="store_true",
                        help="open the scan screen and print the result list")
    args = parser.parse_args()

    with serial.Serial(args.port, args.baud, timeout=0.05,
                       write_timeout=2.0) as ser:
        ser.dtr = True
        ser.rts = True
        ser.reset_input_buffer()
        time.sleep(0.3)

        screen = Screen()
        read_quiet(ser, screen)

        if args.tour:
            tour(ser, screen)
        if args.scan:
            scan(ser, screen)
        if args.save_name:
            save_name(ser, screen, args.save_name)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())