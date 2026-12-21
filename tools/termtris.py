#!/usr/bin/env python3
"""Termtris - classic ASCII Tetris for the terminal.

Controls
--------
    W                          rotate clockwise
    A / D                      move left / right
    S                          soft drop
    Z                          rotate counter-clockwise (optional)
    space                      hard drop
    P                          pause / resume
    R                          restart (after game over)
    Q                          quit

    Arrow keys also work as alternatives to W/A/S/D.
"""

from __future__ import annotations

import curses
import random
import time
from dataclasses import dataclass

# ---------------------------------------------------------------------------
# Layout and game constants
# ---------------------------------------------------------------------------
FIELD_W = 10            # playfield width in cells
FIELD_H = 20            # playfield height in cells
CELL_W = 2              # characters per cell ("[]")

SIDE_W = 18             # width of the left and right panels
GAP = 2                 # blank columns between panels
FIELD_BOX_W = FIELD_W * CELL_W + 2
FIELD_BOX_H = FIELD_H + 2
TOTAL_W = FIELD_BOX_W + 2 * (GAP + SIDE_W)

INFO_H = 21             # left panel height
NEXT_H = 8              # right panel height
PREVIEW_H = 4           # rows reserved for the next-piece preview

PIECE_ORDER = ("I", "O", "T", "S", "Z", "J", "L")
PIECE_ID = {name: index + 1 for index, name in enumerate(PIECE_ORDER)}

# The seven tetrominoes.  '#' is a block, '.' is empty.
SHAPES = {
    "I": ("....", "####", "....", "...."),
    "O": ("##", "##"),
    "T": (".#.", "###", "..."),
    "S": (".##", "##.", "..."),
    "Z": ("##.", ".##", "..."),
    "J": ("#..", "###", "..."),
    "L": ("..#", "###", "..."),
}

# Seconds per gravity step, indexed by level.  (Classic-ish curve.)
FALL_DELAYS = (
    0.80, 0.72, 0.63, 0.55, 0.47, 0.38, 0.30, 0.22,
    0.13, 0.10, 0.08, 0.08, 0.08, 0.07, 0.07, 0.07,
    0.05, 0.05, 0.05, 0.03,
)

# Original-style line clear values, multiplied by the current level.
LINE_SCORES = (0, 40, 100, 300, 1200)


def _rotate_cw(matrix):
    """Return a square matrix rotated 90 degrees clockwise."""
    return [list(row) for row in zip(*matrix[::-1])]


def _build_rotations():
    rotations = {}
    for name in PIECE_ORDER:
        matrix = [[c == "#" for c in row] for row in SHAPES[name]]
        states = []
        for _ in range(4):
            states.append(matrix)
            matrix = _rotate_cw(matrix)
        rotations[name] = states
    return rotations


ROTATIONS = _build_rotations()


# ---------------------------------------------------------------------------
# Game model
# ---------------------------------------------------------------------------
@dataclass
class Piece:
    name: str
    x: int
    y: int
    rotation: int = 0


class Tetris:
    def __init__(self, high: int = 0):
        self.board = [[None] * FIELD_W for _ in range(FIELD_H)]
        self.bag: list[str] = []
        self.next_name = self._take_from_bag()
        self.current: Piece | None = None
        self.score = 0
        self.lines = 0
        self.level = 1
        self.high = high
        self.game_over = False
        self.paused = False
        self._spawn()

    # -- piece generation --------------------------------------------------
    def _take_from_bag(self) -> str:
        """Seven-bag randomizer: every piece appears once per bag."""
        if not self.bag:
            self.bag = list(PIECE_ORDER)
            random.shuffle(self.bag)
        return self.bag.pop()

    def _spawn(self) -> None:
        name = self.next_name
        width = len(ROTATIONS[name][0][0])
        self.current = Piece(name, (FIELD_W - width) // 2, 0)
        self.next_name = self._take_from_bag()
        if self._collides(self.current):
            self.game_over = True
            self.high = max(self.high, self.score)

    # -- collision / movement ---------------------------------------------
    def _collides(self, piece, dx=0, dy=0, rotation=None) -> bool:
        rot = piece.rotation if rotation is None else rotation
        for r, row in enumerate(ROTATIONS[piece.name][rot]):
            for c, filled in enumerate(row):
                if not filled:
                    continue
                x = piece.x + c + dx
                y = piece.y + r + dy
                if x < 0 or x >= FIELD_W or y < 0 or y >= FIELD_H:
                    return True
                if self.board[y][x] is not None:
                    return True
        return False

    def _cells(self, piece):
        for r, row in enumerate(ROTATIONS[piece.name][piece.rotation]):
            for c, filled in enumerate(row):
                if filled:
                    yield piece.y + r, piece.x + c

    def move(self, dx: int, dy: int) -> bool:
        if self.game_over or self.paused or self.current is None:
            return False
        if self._collides(self.current, dx, dy):
            return False
        self.current.x += dx
        self.current.y += dy
        return True

    def rotate(self, step: int = 1) -> bool:
        if self.game_over or self.paused or self.current is None:
            return False
        piece = self.current
        rotation = (piece.rotation + step) % 4
        # Simple wall kicks, no complex SRS tables.
        for dx, dy in ((0, 0), (-1, 0), (1, 0), (-2, 0), (2, 0), (0, -1)):
            if not self._collides(piece, dx, dy, rotation):
                piece.rotation = rotation
                piece.x += dx
                piece.y += dy
                return True
        return False

    def soft_drop(self) -> None:
        if self.game_over or self.paused:
            return
        if self.move(0, 1):
            self._add_score(1)
        else:
            self._lock()

    def hard_drop(self) -> None:
        if self.game_over or self.paused:
            return
        distance = 0
        while self.move(0, 1):
            distance += 1
        if distance:
            self._add_score(distance * 2)
        self._lock()

    def step(self) -> None:
        """One gravity tick."""
        if self.game_over or self.paused:
            return
        if not self.move(0, 1):
            self._lock()

    # -- locking / clearing ------------------------------------------------
    def _lock(self) -> None:
        if self.current is None:
            return
        for y, x in self._cells(self.current):
            if 0 <= y < FIELD_H and 0 <= x < FIELD_W:
                self.board[y][x] = self.current.name
        self._clear_lines()
        self._spawn()

    def _clear_lines(self) -> None:
        kept = [row for row in self.board if any(cell is None for cell in row)]
        cleared = FIELD_H - len(kept)
        if not cleared:
            return
        self.board = [[None] * FIELD_W for _ in range(cleared)] + kept
        self._add_score(LINE_SCORES[min(cleared, 4)] * self.level)
        self.lines += cleared
        self.level = min(len(FALL_DELAYS), self.lines // 10 + 1)

    def _add_score(self, points: int) -> None:
        self.score += points
        if self.score > self.high:
            self.high = self.score

    def fall_delay(self) -> float:
        return FALL_DELAYS[min(self.level - 1, len(FALL_DELAYS) - 1)]

    def restart(self) -> None:
        high = self.high
        self.__init__(high=high)


# ---------------------------------------------------------------------------
# Rendering helpers
# ---------------------------------------------------------------------------
def _put(win, y: int, x: int, text: str, attr: int = 0) -> None:
    """Write text, clipping instead of raising at screen edges."""
    max_y, max_x = win.getmaxyx()
    if y < 0 or y >= max_y or x >= max_x or not text:
        return
    if x < 0:
        text = text[-x:]
        x = 0
    try:
        win.addstr(y, x, text[: max_x - x], attr)
    except curses.error:
        pass


def _fill(win, top: int, left: int, height: int, width: int, attr: int = 0) -> None:
    blank = " " * width
    for row in range(height):
        _put(win, top + row, left, blank, attr)


def _draw_box(win, top: int, left: int, height: int, width: int, attr: int = 0) -> None:
    edge = "+" + "-" * (width - 2) + "+"
    _put(win, top, left, edge, attr)
    for row in range(1, height - 1):
        _put(win, top + row, left, "|", attr)
        _put(win, top + row, left + width - 1, "|", attr)
    _put(win, top + height - 1, left, edge, attr)


def _piece_attr(name: str, use_color: bool) -> int:
    attr = curses.A_BOLD
    if use_color:
        attr |= curses.color_pair(PIECE_ID[name])
    return attr


def _trim(matrix):
    """Trim empty rows/columns from a piece matrix for preview drawing."""
    rows = [r for r, row in enumerate(matrix) if any(row)]
    if not rows:
        return []
    cols = [c for c in range(len(matrix[0])) if any(row[c] for row in matrix)]
    return [row[cols[0]: cols[-1] + 1] for row in matrix[rows[0]: rows[-1] + 1]]


def _draw_field(win, game: Tetris, top: int, left: int, use_color: bool) -> None:
    _draw_box(win, top, left, FIELD_BOX_H, FIELD_BOX_W)
    for r in range(FIELD_H):
        for c in range(FIELD_W):
            name = game.board[r][c]
            if name is not None:
                _put(win, top + 1 + r, left + 1 + c * CELL_W, "[]",
                     _piece_attr(name, use_color))

    if game.current is not None and not game.game_over:
        for r, c in game._cells(game.current):
            if 0 <= r < FIELD_H and 0 <= c < FIELD_W:
                _put(win, top + 1 + r, left + 1 + c * CELL_W, "[]",
                     _piece_attr(game.current.name, use_color))


def _draw_info_panel(win, game: Tetris, top: int, left: int) -> None:
    _draw_box(win, top, left, INFO_H, SIDE_W)

    title = "T E T R I S"
    _put(win, top + 1, left + (SIDE_W - len(title)) // 2, title, curses.A_BOLD)
    _put(win, top + 2, left, "+" + "-" * (SIDE_W - 2) + "+")

    def stat(row: int, label: str, value) -> None:
        _put(win, top + row, left + 2, label)
        text = str(value)
        _put(win, top + row, left + SIDE_W - 2 - len(text), text, curses.A_BOLD)

    stat(3, "SCORE", game.score)
    stat(4, "", "")
    stat(5, "LEVEL", game.level)
    stat(6, "", "")
    stat(7, "LINES", game.lines)
    stat(8, "", "")
    stat(9, "HI-SCORE", game.high)
    stat(10, "", "")

    _put(win, top + 11, left, "+" + "-" * (SIDE_W - 2) + "+")
    _put(win, top + 12, left + 2, "CONTROLS")

    controls = (
        ("W", "rotate"),
        ("A", "left"),
        ("S", "down"),
        ("D", "right"),
        ("SPACE", "drop"),
        ("P", "pause"),
        ("Q", "quit"),
    )
    for i, (key, action) in enumerate(controls):
        _put(win, top + 13 + i, left + 2, f"{key:<6}{action}")


def _draw_next_panel(win, game: Tetris, top: int, left: int, use_color: bool) -> None:
    _draw_box(win, top, left, NEXT_H, SIDE_W)
    title = "NEXT"
    _put(win, top + 1, left + (SIDE_W - len(title)) // 2, title, curses.A_BOLD)
    _put(win, top + 2, left, "+" + "-" * (SIDE_W - 2) + "+")

    matrix = _trim(ROTATIONS[game.next_name][0])
    if not matrix:
        return
    piece_h = len(matrix)
    piece_w = len(matrix[0])
    inner_w = SIDE_W - 2
    off_y = top + 3 + (PREVIEW_H - piece_h) // 2
    off_x = left + 1 + (inner_w - piece_w * CELL_W) // 2
    for r, row in enumerate(matrix):
        for c, filled in enumerate(row):
            if filled:
                _put(win, off_y + r, off_x + c * CELL_W, "[]",
                     _piece_attr(game.next_name, use_color))


def _draw_overlay(win, field_top: int, field_left: int, lines: list[str]) -> None:
    width = max(len(line) for line in lines) + 4
    height = len(lines) + 2
    top = field_top + (FIELD_BOX_H - height) // 2
    left = field_left + (FIELD_BOX_W - width) // 2
    attr = curses.A_REVERSE
    _fill(win, top, left, height, width, attr)
    _draw_box(win, top, left, height, width, attr)
    for i, line in enumerate(lines):
        _put(win, top + 1 + i, left + (width - len(line)) // 2, line,
             attr | curses.A_BOLD)


def draw(stdscr, game: Tetris, use_color: bool) -> None:
    h, w = stdscr.getmaxyx()
    stdscr.erase()

    if w < TOTAL_W or h < FIELD_BOX_H:
        message = (
            "Terminal too small",
            f"Need {TOTAL_W}x{FIELD_BOX_H}, have {w}x{h}",
            "Resize the window or press Q to quit",
        )
        start = max(0, h // 2 - len(message) // 2)
        for i, line in enumerate(message):
            _put(stdscr, start + i, max(0, (w - len(line)) // 2), line,
                 curses.A_BOLD if i == 0 else 0)
        stdscr.refresh()
        return

    field_top = max(0, (h - FIELD_BOX_H) // 2)
    field_left = (w - FIELD_BOX_W) // 2
    left_x = field_left - GAP - SIDE_W
    right_x = field_left + FIELD_BOX_W + GAP

    _draw_info_panel(stdscr, game, field_top, left_x)
    _draw_field(stdscr, game, field_top, field_left, use_color)
    _draw_next_panel(stdscr, game, field_top, right_x, use_color)

    if game.game_over:
        _draw_overlay(stdscr, field_top, field_left,
                      ["GAME OVER", "R restart   Q quit"])
    elif game.paused:
        _draw_overlay(stdscr, field_top, field_left,
                      ["PAUSED", "P to resume"])

    stdscr.refresh()


# ---------------------------------------------------------------------------
# Curses setup and main loop
# ---------------------------------------------------------------------------
def _init_colors() -> bool:
    if not curses.has_colors():
        return False
    try:
        curses.start_color()
    except curses.error:
        return False

    try:
        curses.use_default_colors()
        background = -1
    except curses.error:
        background = curses.COLOR_BLACK

    palette = (
        curses.COLOR_CYAN,     # I
        curses.COLOR_YELLOW,   # O
        curses.COLOR_MAGENTA,  # T
        curses.COLOR_GREEN,    # S
        curses.COLOR_RED,      # Z
        curses.COLOR_BLUE,     # J
        curses.COLOR_WHITE,    # L
    )
    try:
        for index, color in enumerate(palette, start=1):
            curses.init_pair(index, color, background)
    except curses.error:
        return False
    return True


def main(stdscr) -> None:
    try:
        curses.curs_set(0)
    except curses.error:
        pass
    stdscr.keypad(True)
    stdscr.timeout(16)  # ~60 fps input/tick loop
    use_color = _init_colors()

    game = Tetris()
    last_fall = time.monotonic()

    while True:
        key = stdscr.getch()
        while key != -1:
            if key in (ord("q"), ord("Q")):
                return

            if game.game_over:
                if key in (ord("r"), ord("R")):
                    game.restart()
                    last_fall = time.monotonic()
            elif key in (ord("p"), ord("P")):
                game.paused = not game.paused
                last_fall = time.monotonic()
            elif not game.paused:
                if key in (curses.KEY_LEFT, ord("a"), ord("A")):
                    game.move(-1, 0)
                elif key in (curses.KEY_RIGHT, ord("d"), ord("D")):
                    game.move(1, 0)
                elif key in (curses.KEY_DOWN, ord("s"), ord("S")):
                    game.soft_drop()
                    last_fall = time.monotonic()
                elif key in (curses.KEY_UP, ord("w"), ord("W"), ord("x"), ord("X")):
                    game.rotate(1)
                elif key in (ord("z"), ord("Z")):
                    game.rotate(-1)
                elif key == ord(" "):
                    game.hard_drop()
                    last_fall = time.monotonic()

            key = stdscr.getch()

        now = time.monotonic()
        if not game.paused and not game.game_over:
            if now - last_fall >= game.fall_delay():
                game.step()
                last_fall = now
        else:
            last_fall = now

        draw(stdscr, game, use_color)


if __name__ == "__main__":
    try:
        curses.wrapper(main)
    except KeyboardInterrupt:
        pass