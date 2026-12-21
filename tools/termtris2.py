"""Termtris: a classic falling-block puzzle for the terminal.

A self-contained Tetris clone using only the Python standard library and
curses.  It can be run directly with ``python3 termtris.py``.
"""

from __future__ import annotations

import argparse
import curses
import locale
import os
import random
import sys
import time
from collections.abc import Sequence
from dataclasses import dataclass
from typing import Any

__version__ = "1.0.0"

# ===========================================================================
# Game logic (no dependency on curses)
# ===========================================================================

BOARD_WIDTH = 10
BOARD_HEIGHT = 20
PIECE_KINDS = ("I", "O", "T", "S", "Z", "J", "L")
LINES_PER_LEVEL = 10

LINE_SCORES = {1: 100, 2: 300, 3: 500, 4: 800}

# Offsets tried in order when rotating: in place, one/two columns left or
# right, then one row up (a small wall/floor kick set).
ROTATION_KICKS = ((0, 0), (-1, 0), (1, 0), (-2, 0), (2, 0), (0, -1))


def _parse_shape(rows: tuple[str, ...]) -> tuple[tuple[bool, ...], ...]:
    return tuple(tuple(cell == "X" for cell in row) for row in rows)


# Four clockwise rotation states per piece (0 = spawn, 1 = right, 2 = 180,
# 3 = left).  The grids are square so rotating never needs a translation.
_PIECE_ROWS: dict[str, tuple[tuple[str, ...], ...]] = {
    "I": (
        ("....", "XXXX", "....", "...."),
        ("..X.", "..X.", "..X.", "..X."),
        ("....", "....", "XXXX", "...."),
        (".X..", ".X..", ".X..", ".X.."),
    ),
    "O": (
        ("XX", "XX"),
        ("XX", "XX"),
        ("XX", "XX"),
        ("XX", "XX"),
    ),
    "T": (
        (".X.", "XXX", "..."),
        (".X.", ".XX", ".X."),
        ("...", "XXX", ".X."),
        (".X.", "XX.", ".X."),
    ),
    "S": (
        (".XX", "XX.", "..."),
        (".X.", ".XX", "..X"),
        ("...", ".XX", "XX."),
        ("X..", "XX.", ".X."),
    ),
    "Z": (
        ("XX.", ".XX", "..."),
        ("..X", ".XX", ".X."),
        ("...", "XX.", ".XX"),
        (".X.", "XX.", "X.."),
    ),
    "J": (
        ("X..", "XXX", "..."),
        (".XX", ".X.", ".X."),
        ("...", "XXX", "..X"),
        (".X.", ".X.", "XX."),
    ),
    "L": (
        ("..X", "XXX", "..."),
        (".X.", ".X.", ".XX"),
        ("...", "XXX", "X.."),
        ("XX.", ".X.", ".X."),
    ),
}

SHAPES: dict[str, tuple[tuple[tuple[bool, ...], ...], ...]] = {
    kind: tuple(_parse_shape(rows) for rows in rotations)
    for kind, rotations in _PIECE_ROWS.items()
}

# Precomputed (row, column) offsets of the filled cells for every rotation.
SHAPE_CELLS: dict[str, tuple[tuple[tuple[int, int], ...], ...]] = {
    kind: tuple(
        tuple(
            (row, col)
            for row, cells in enumerate(shape)
            for col, filled in enumerate(cells)
            if filled
        )
        for shape in rotations
    )
    for kind, rotations in SHAPES.items()
}

SHAPE_SIZES: dict[str, int] = {
    kind: len(SHAPES[kind][0]) for kind in PIECE_KINDS
}

Cell = str | None
Board = list[list[Cell]]


@dataclass
class ActivePiece:
    """The falling piece currently controlled by the player."""

    kind: str
    rotation: int
    x: int
    y: int


def preview_cells(kind: str, box_size: int = 4) -> frozenset[tuple[int, int]]:
    """Return the spawn shape of *kind* centred inside a square preview box."""

    cells = SHAPE_CELLS[kind][0]
    min_row = min(row for row, _ in cells)
    max_row = max(row for row, _ in cells)
    min_col = min(col for _, col in cells)
    max_col = max(col for _, col in cells)

    height = max_row - min_row + 1
    width = max_col - min_col + 1
    row_offset = (box_size - height) // 2
    col_offset = (box_size - width) // 2

    return frozenset(
        (row - min_row + row_offset, col - min_col + col_offset)
        for row, col in cells
    )


class Game:
    """A single game of termtris."""

    def __init__(self, rng: random.Random | None = None) -> None:
        self._rng = rng if rng is not None else random.Random()
        self.board: Board = []
        self.score = 0
        self.level = 1
        self.lines = 0
        self.paused = False
        self.over = False
        self.active: ActivePiece | None = None
        self.next_kind = PIECE_KINDS[0]
        self._bag: list[str] = []
        self.reset()

    # ------------------------------------------------------------------ setup
    def reset(self) -> None:
        """Start a fresh game (used for both initial setup and restart)."""

        self.board = [[None] * BOARD_WIDTH for _ in range(BOARD_HEIGHT)]
        self.score = 0
        self.level = 1
        self.lines = 0
        self.paused = False
        self.over = False
        self.active = None
        self._bag = []
        self.next_kind = self._draw_kind()
        self._spawn_next()

    def _draw_kind(self) -> str:
        """Draw the next piece from a shuffled seven-piece bag."""

        if not self._bag:
            self._bag = list(PIECE_KINDS)
            self._rng.shuffle(self._bag)
        return self._bag.pop()

    def _spawn_next(self) -> None:
        kind = self.next_kind
        self.next_kind = self._draw_kind()
        size = SHAPE_SIZES[kind]
        x = (BOARD_WIDTH - size) // 2
        self.active = ActivePiece(kind=kind, rotation=0, x=x, y=0)
        if self._collides(kind, 0, x, 0):
            self.over = True

    # ------------------------------------------------------------- properties
    @property
    def gravity_interval(self) -> float:
        """Seconds between automatic downward steps at the current level."""

        level = self.level
        return max(0.05, 0.8 * (0.8 - (level - 1) * 0.007) ** (level - 1))

    # --------------------------------------------------------------- geometry
    def _collides(self, kind: str, rotation: int, x: int, y: int) -> bool:
        for dr, dc in SHAPE_CELLS[kind][rotation % 4]:
            row = y + dr
            col = x + dc
            if row < 0 or row >= BOARD_HEIGHT:
                return True
            if col < 0 or col >= BOARD_WIDTH:
                return True
            if self.board[row][col] is not None:
                return True
        return False

    def _can_control(self) -> bool:
        return (
            self.active is not None
            and not self.over
            and not self.paused
        )

    def active_cells(self) -> list[tuple[int, int]]:
        """Board coordinates currently occupied by the falling piece."""

        piece = self.active
        if piece is None or self.over:
            return []
        return [
            (piece.y + dr, piece.x + dc)
            for dr, dc in SHAPE_CELLS[piece.kind][piece.rotation % 4]
        ]

    def ghost_y(self) -> int | None:
        """Row where the active piece would land after a hard drop."""

        piece = self.active
        if piece is None or self.over:
            return None
        y = piece.y
        while not self._collides(piece.kind, piece.rotation, piece.x, y + 1):
            y += 1
        return y

    def ghost_cells(self) -> list[tuple[int, int]]:
        """Landing-position cells used to draw the ghost piece."""

        piece = self.active
        y = self.ghost_y()
        if piece is None or y is None:
            return []
        return [
            (y + dr, piece.x + dc)
            for dr, dc in SHAPE_CELLS[piece.kind][piece.rotation % 4]
        ]

    # ---------------------------------------------------------------- controls
    def move_left(self) -> bool:
        if not self._can_control():
            return False
        piece = self.active
        assert piece is not None
        if self._collides(piece.kind, piece.rotation, piece.x - 1, piece.y):
            return False
        piece.x -= 1
        return True

    def move_right(self) -> bool:
        if not self._can_control():
            return False
        piece = self.active
        assert piece is not None
        if self._collides(piece.kind, piece.rotation, piece.x + 1, piece.y):
            return False
        piece.x += 1
        return True

    def rotate(self) -> bool:
        """Rotate the active piece clockwise, with simple wall kicks."""

        if not self._can_control():
            return False
        piece = self.active
        assert piece is not None
        rotation = (piece.rotation + 1) % 4
        for dx, dy in ROTATION_KICKS:
            new_x = piece.x + dx
            new_y = piece.y + dy
            if not self._collides(piece.kind, rotation, new_x, new_y):
                piece.rotation = rotation
                piece.x = new_x
                piece.y = new_y
                return True
        return False

    def soft_drop(self) -> bool:
        """Move down one row for one point, or lock if already resting."""

        if not self._can_control():
            return False
        piece = self.active
        assert piece is not None
        if not self._collides(piece.kind, piece.rotation, piece.x, piece.y + 1):
            piece.y += 1
            self.score += 1
            return True
        self._lock_piece()
        return False

    def hard_drop(self) -> int:
        """Drop to the bottom immediately, scoring two points per row."""

        if not self._can_control():
            return 0
        piece = self.active
        assert piece is not None
        distance = 0
        while not self._collides(
            piece.kind, piece.rotation, piece.x, piece.y + distance + 1
        ):
            distance += 1
        piece.y += distance
        self.score += 2 * distance
        self._lock_piece()
        return distance

    def tick(self) -> bool:
        """Advance gravity by one row; lock the piece if it cannot fall.

        Returns ``True`` when the piece moved down and ``False`` otherwise
        (including when the game is paused or over).
        """

        if not self._can_control():
            return False
        piece = self.active
        assert piece is not None
        if not self._collides(piece.kind, piece.rotation, piece.x, piece.y + 1):
            piece.y += 1
            return True
        self._lock_piece()
        return False

    def toggle_pause(self) -> None:
        if not self.over:
            self.paused = not self.paused

    # ------------------------------------------------------------------ locking
    def _lock_piece(self) -> None:
        piece = self.active
        if piece is None:
            return

        for dr, dc in SHAPE_CELLS[piece.kind][piece.rotation % 4]:
            row = piece.y + dr
            col = piece.x + dc
            if 0 <= row < BOARD_HEIGHT and 0 <= col < BOARD_WIDTH:
                self.board[row][col] = piece.kind
        self.active = None

        cleared = self._clear_full_lines()
        if cleared:
            self.score += LINE_SCORES[cleared] * self.level
            self.lines += cleared
            self.level = 1 + self.lines // LINES_PER_LEVEL

        self._spawn_next()

    def _clear_full_lines(self) -> int:
        remaining = [
            row for row in self.board if any(cell is None for cell in row)
        ]
        cleared = BOARD_HEIGHT - len(remaining)
        if cleared:
            empty_rows: Board = [
                [None] * BOARD_WIDTH for _ in range(cleared)
            ]
            self.board = empty_rows + remaining
        return cleared


# ===========================================================================
# Curses user interface
# ===========================================================================
#
# The screen is split into three framed columns:
#
#     +------------------+  +--------------------+  +--------------+
#     | score / controls |  |      playfield     |  |  next block  |
#     +------------------+  +--------------------+  +--------------+
#
# Pieces are drawn as plain "[]" blocks without colour or a landing shadow.

CELL_WIDTH = 2
LEFT_PANEL_WIDTH = 22
BOARD_PANEL_WIDTH = BOARD_WIDTH * CELL_WIDTH + 2
RIGHT_PANEL_WIDTH = 14
PANEL_HEIGHT = BOARD_HEIGHT + 2
COLUMN_GAP = 2

TOTAL_WIDTH = (
    LEFT_PANEL_WIDTH + COLUMN_GAP + BOARD_PANEL_WIDTH + COLUMN_GAP + RIGHT_PANEL_WIDTH
)
TOTAL_HEIGHT = PANEL_HEIGHT

FRAME_MS = 16

CONTROLS: tuple[tuple[str, str], ...] = (
    ("W", "Rotate"),
    ("A", "Move left"),
    ("S", "Soft drop"),
    ("D", "Move right"),
    ("SPACE", "Hard drop"),
    ("P", "Pause"),
    ("R", "Restart"),
    ("Q", "Quit"),
)

# Curses colour-pair numbers for the interface chrome.
PAIR_ACCENT = 8
PAIR_MUTED = 9
PAIR_BORDER = 10
PAIR_ALERT = 11

_RESET_GRAVITY_ACTIONS = frozenset(
    {"soft_drop", "hard_drop", "pause", "resume", "restart"}
)


@dataclass(frozen=True)
class Glyphs:
    horizontal: str
    vertical: str
    top_left: str
    top_right: str
    bottom_left: str
    bottom_right: str
    block: str
    ghost: str


UNICODE_GLYPHS = Glyphs("─", "│", "┌", "┐", "└", "┘", "[]", "[]")
ASCII_GLYPHS = Glyphs("-", "|", "+", "+", "+", "+", "[]", "[]")


@dataclass(frozen=True)
class Layout:
    left_x: int
    board_x: int
    right_x: int
    top: int


def center_text(text: str, width: int) -> str:
    """Truncate or centre *text* in a field exactly *width* characters wide."""

    if width <= 0:
        return ""
    if len(text) >= width:
        return text[:width]
    left = (width - len(text)) // 2
    right = width - len(text) - left
    return " " * left + text + " " * right


def _unicode_locale() -> bool:
    encoding = (locale.getpreferredencoding(False) or "").lower()
    return encoding.replace("-", "").replace("_", "").startswith("utf")


def choose_glyphs(ascii_only: bool = False) -> Glyphs:
    """Pick Unicode glyphs when the locale supports them, ASCII otherwise."""

    if ascii_only or not _unicode_locale():
        return ASCII_GLYPHS
    return UNICODE_GLYPHS


def compute_layout(width: int, height: int) -> Layout | None:
    """Return the three-column layout, or ``None`` if it does not fit."""

    if width < TOTAL_WIDTH or height < TOTAL_HEIGHT:
        return None
    left_x = (width - TOTAL_WIDTH) // 2
    return Layout(
        left_x=left_x,
        board_x=left_x + LEFT_PANEL_WIDTH + COLUMN_GAP,
        right_x=left_x + LEFT_PANEL_WIDTH + COLUMN_GAP + BOARD_PANEL_WIDTH + COLUMN_GAP,
        top=(height - TOTAL_HEIGHT) // 2,
    )


def handle_key(game: Game, key: int) -> str:
    """Apply one key press to *game* and return an action name.

    W / A / S / D and the space bar are the primary controls.  Arrow keys are
    accepted as optional aliases.  P pauses, R restarts and Q quits.
    """

    ch = chr(key).lower() if 0 <= key < 256 else ""

    if ch == "q":
        return "quit"
    if ch == "r":
        game.reset()
        return "restart"

    if game.over:
        if key in (ord(" "), 10, 13, curses.KEY_ENTER):
            game.reset()
            return "restart"
        return "none"

    if ch == "p":
        game.toggle_pause()
        return "pause" if game.paused else "resume"

    if game.paused:
        return "none"

    if ch == "w" or key == curses.KEY_UP:
        game.rotate()
        return "rotate"
    if ch == "a" or key == curses.KEY_LEFT:
        game.move_left()
        return "move_left"
    if ch == "s" or key == curses.KEY_DOWN:
        game.soft_drop()
        return "soft_drop"
    if ch == "d" or key == curses.KEY_RIGHT:
        game.move_right()
        return "move_right"
    if key == ord(" "):
        game.hard_drop()
        return "hard_drop"
    return "none"


class Renderer:
    """Draws the complete termtris screen onto a curses window."""

    def __init__(self, screen: Any, game: Game, *, ascii_only: bool = False) -> None:
        self.screen = screen
        self.game = game
        self.glyphs = choose_glyphs(ascii_only)
        self._colors = False
        self._rich_colors = False
        self._pair_count = 0
        self._init_colors()
        self._init_attributes()

    # ----------------------------------------------------------------- colours
    def _init_colors(self) -> None:
        try:
            if not curses.has_colors():
                return
            curses.start_color()
            self._pair_count = int(getattr(curses, "COLOR_PAIRS", 0))
            if self._pair_count <= 1:
                return

            try:
                curses.use_default_colors()
                background = -1
            except curses.error:
                background = curses.COLOR_BLACK

            rich = int(getattr(curses, "COLORS", 0)) >= 256

            if rich:
                text_colors = {
                    PAIR_ACCENT: 51,
                    PAIR_MUTED: 245,
                    PAIR_BORDER: 240,
                    PAIR_ALERT: 203,
                }
            else:
                text_colors = {
                    PAIR_ACCENT: curses.COLOR_CYAN,
                    PAIR_MUTED: curses.COLOR_WHITE,
                    PAIR_BORDER: curses.COLOR_BLUE,
                    PAIR_ALERT: curses.COLOR_RED,
                }
            for pair, fg in text_colors.items():
                self._init_pair(pair, fg, background)

            self._colors = True
            self._rich_colors = rich
        except curses.error:
            self._colors = False

    def _init_pair(self, pair: int, fg: int, bg: int) -> None:
        if pair >= self._pair_count:
            return
        try:
            curses.init_pair(pair, fg, bg)
        except (curses.error, ValueError):
            pass

    def _cp(self, pair: int) -> int:
        if not self._colors or pair >= self._pair_count:
            return 0
        return curses.color_pair(pair)

    def _init_attributes(self) -> None:
        self.attr_border = self._cp(PAIR_BORDER)
        self.attr_title = self._cp(PAIR_ACCENT) | curses.A_BOLD
        self.attr_label = self._cp(PAIR_MUTED)
        self.attr_key = self._cp(PAIR_ACCENT) | curses.A_BOLD
        self.attr_value = curses.A_BOLD
        self.attr_alert = self._cp(PAIR_ALERT) | curses.A_BOLD
        self.attr_overlay_pause = (
            self._cp(PAIR_ACCENT) | curses.A_REVERSE | curses.A_BOLD
        )
        self.attr_overlay_over = (
            self._cp(PAIR_ALERT) | curses.A_REVERSE | curses.A_BOLD
        )

        # The 8-colour palette has no subtle grey/blue shades, so dim those
        # elements instead.  Without colour support they remain differentiated
        # from values by brightness alone.
        if not self._rich_colors:
            self.attr_label |= curses.A_DIM
            self.attr_border |= curses.A_DIM

    def _piece_attr(self, kind: str, *, ghost: bool = False) -> int:
        return 0

    # ------------------------------------------------------------- primitives
    def _put(self, row: int, col: int, text: str, attr: int = 0) -> None:
        """Write text, clipping at the window edges and ignoring curses errors."""

        height, width = self.screen.getmaxyx()
        if not text or row < 0 or row >= height or col >= width:
            return
        if col < 0:
            text = text[-col:]
            col = 0
        available = width - col
        if available <= 0 or not text:
            return
        try:
            self.screen.addnstr(row, col, text, available, attr)
        except curses.error:
            # Writing the bottom-right cell raises an error after succeeding.
            pass

    def _draw_frame(self, x: int, y: int, width: int, height: int) -> None:
        g = self.glyphs
        attr = self.attr_border
        self._put(
            y,
            x,
            g.top_left + g.horizontal * (width - 2) + g.top_right,
            attr,
        )
        self._put(
            y + height - 1,
            x,
            g.bottom_left + g.horizontal * (width - 2) + g.bottom_right,
            attr,
        )
        for row in range(y + 1, y + height - 1):
            self._put(row, x, g.vertical, attr)
            self._put(row, x + width - 1, g.vertical, attr)

    # ------------------------------------------------------------------ drawing
    def draw(self) -> None:
        """Redraw the entire screen and flush it to the terminal."""

        self.screen.erase()
        height, width = self.screen.getmaxyx()
        layout = compute_layout(width, height)

        if layout is None:
            self._draw_too_small(width, height)
        else:
            self._draw_left_panel(layout.left_x, layout.top)
            self._draw_board(layout.board_x, layout.top)
            self._draw_next_panel(layout.right_x, layout.top)
            self._draw_overlay(layout.board_x, layout.top)

        self.screen.refresh()

    def _draw_too_small(self, width: int, height: int) -> None:
        short = f"Min {TOTAL_WIDTH}x{TOTAL_HEIGHT}"
        lines = (
            ("Terminal too small", self.attr_title),
            (f"Need at least {TOTAL_WIDTH} columns x {TOTAL_HEIGHT} rows", 0),
            (f"Current size: {width} columns x {height} rows", self.attr_label),
        )
        if height >= len(lines) and width >= 24:
            top = (height - len(lines)) // 2
            for offset, (text, attr) in enumerate(lines):
                self._put(top + offset, max(0, (width - len(text)) // 2), text, attr)
        elif height >= 1:
            self._put(0, max(0, (width - len(short)) // 2), short, self.attr_title)

    def _draw_left_panel(self, x: int, top: int) -> None:
        self._draw_frame(x, top, LEFT_PANEL_WIDTH, PANEL_HEIGHT)
        gx, gy = x + 1, top + 1
        inner = LEFT_PANEL_WIDTH - 2
        game = self.game

        self._put(gy, gx, center_text("TERMTRIS", inner), self.attr_title)

        self._put(gy + 2, gx + 1, "SCORE", self.attr_label)
        self._put(gy + 3, gx + 1, f"{game.score:07d}", self.attr_value)

        self._put(gy + 5, gx + 1, "LEVEL", self.attr_label)
        self._put(gy + 5, gx + 12, "LINES", self.attr_label)
        self._put(gy + 6, gx + 1, str(game.level), self.attr_value)
        self._put(gy + 6, gx + 12, str(game.lines), self.attr_value)

        self._put(gy + 8, gx + 1, "CONTROLS", self.attr_label)
        for index, (key, description) in enumerate(CONTROLS):
            row = gy + 9 + index
            self._put(row, gx + 1, key, self.attr_key)
            self._put(row, gx + 7, description, 0)

        self._put(
            gy + 18,
            gx,
            self.glyphs.horizontal * inner,
            self.attr_border,
        )
        if game.over:
            status, status_attr = "Game over", self.attr_alert
        elif game.paused:
            status, status_attr = "Paused", self.attr_title
        else:
            status, status_attr = "Playing", self.attr_label
        self._put(
            gy + 19,
            gx,
            center_text(f"Status: {status}", inner),
            status_attr,
        )

    def _draw_board(self, x: int, top: int) -> None:
        self._draw_frame(x, top, BOARD_PANEL_WIDTH, PANEL_HEIGHT)
        gx, gy = x + 1, top + 1
        game = self.game

        # (row, col) -> (piece kind, is ghost)
        cells: dict[tuple[int, int], tuple[str, bool]] = {}
        for row, board_row in enumerate(game.board):
            for col, kind in enumerate(board_row):
                if kind is not None:
                    cells[(row, col)] = (kind, False)

        piece = game.active
        if piece is not None and not game.over:
            for row, col in game.active_cells():
                cells[(row, col)] = (piece.kind, False)

        for (row, col), (kind, is_ghost) in cells.items():
            glyph = self.glyphs.ghost if is_ghost else self.glyphs.block
            self._put(
                gy + row,
                gx + col * CELL_WIDTH,
                glyph,
                self._piece_attr(kind, ghost=is_ghost),
            )

    def _draw_next_panel(self, x: int, top: int) -> None:
        self._draw_frame(x, top, RIGHT_PANEL_WIDTH, PANEL_HEIGHT)
        gx, gy = x + 1, top + 1
        inner = RIGHT_PANEL_WIDTH - 2

        self._put(gy, gx, center_text("NEXT", inner), self.attr_title)

        box = 4
        preview_width = box * CELL_WIDTH
        px = gx + (inner - preview_width) // 2
        py = gy + 3
        kind = self.game.next_kind
        attr = self._piece_attr(kind)
        for row, col in preview_cells(kind, box):
            self._put(py + row, px + col * CELL_WIDTH, self.glyphs.block, attr)

    def _draw_overlay(self, x: int, top: int) -> None:
        game = self.game
        if game.over:
            attr = self.attr_overlay_over
            lines = ("GAME OVER", f"SCORE {game.score}", "R: Restart  Q: Quit")
        elif game.paused:
            attr = self.attr_overlay_pause
            lines = ("PAUSED", "P: Resume", "R: Restart")
        else:
            return

        width = BOARD_WIDTH * CELL_WIDTH
        gx, gy = x + 1, top + 1
        for offset, text in enumerate(lines):
            self._put(gy + 8 + offset, gx, center_text(text, width), attr)


def run(screen: Any, game: Game, *, ascii_only: bool = False) -> None:
    """Run the main game loop until the player quits."""

    renderer = Renderer(screen, game, ascii_only=ascii_only)
    try:
        curses.curs_set(0)
    except curses.error:
        pass
    screen.keypad(True)
    screen.timeout(FRAME_MS)

    last_gravity = time.monotonic()
    dirty = True

    try:
        while True:
            if dirty:
                renderer.draw()
                dirty = False

            key = screen.getch()
            now = time.monotonic()

            if key == curses.KEY_RESIZE:
                dirty = True
            elif key != -1:
                action = handle_key(game, key)
                if action == "quit":
                    break
                dirty = True
                if action in _RESET_GRAVITY_ACTIONS:
                    last_gravity = now

            if not game.over and not game.paused:
                if now - last_gravity >= game.gravity_interval:
                    game.tick()
                    dirty = True
                    last_gravity = now
            else:
                # Do not accumulate time while paused or showing game over.
                last_gravity = now
    finally:
        try:
            curses.curs_set(1)
        except curses.error:
            pass


# ===========================================================================
# Command-line entry point
# ===========================================================================


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="termtris",
        description="A classic Tetris game for the terminal, built with curses.",
    )
    parser.add_argument(
        "--ascii",
        action="store_true",
        help="use ASCII-only block and border characters",
    )
    parser.add_argument(
        "--seed",
        type=int,
        default=None,
        help="seed the randomizer for a reproducible sequence of pieces",
    )
    parser.add_argument(
        "--version",
        action="version",
        version=f"%(prog)s {__version__}",
    )
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    args = build_parser().parse_args(argv)

    if not (sys.stdin.isatty() and sys.stdout.isatty()):
        print(
            "termtris: must be run from an interactive terminal.",
            file=sys.stderr,
        )
        return 1

    term = os.environ.get("TERM", "")
    if not term or term == "dumb":
        print(
            "termtris: this terminal cannot address the screen "
            "(TERM is unset or set to 'dumb').",
            file=sys.stderr,
        )
        return 1

    try:
        locale.setlocale(locale.LC_ALL, "")
    except locale.Error:
        pass

    rng = random.Random(args.seed) if args.seed is not None else None
    game = Game(rng)

    try:
        curses.wrapper(run, game, ascii_only=args.ascii)
    except KeyboardInterrupt:
        return 130
    except curses.error as exc:
        print(
            f"termtris: could not start the terminal UI ({exc}). "
            "Check that TERM names a supported terminal.",
            file=sys.stderr,
        )
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
