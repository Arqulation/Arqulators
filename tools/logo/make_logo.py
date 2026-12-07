#!/usr/bin/env python3
"""Draw the ark-and-lightning logo as true pixel art.

It starts from the traced shapes in logo_trace.py (same folder) and then:
  1. redraws them on one even grid of square art pixels (156 x 156 by default),
     counting thin outlines extra so they are not lost,
  2. removes specks, notches and spurs,
  3. limits the colours: one cyan, one yellow, one navy, and flat sunset bands,
  4. redraws the ring as a true circle of even weight, and the windows as equal squares,
  5. rebuilds the sunset as even flat bands and clears every leftover patch around it,
  6. with --tail, adds a stepped tail to the ring, so the ring reads as a Q.

    python3 make_logo.py -o logo.png              # 156 x 156 art pixels, 1248 x 1248
    python3 make_logo.py -o logo.png -g 78 -p 16  # chunkier
    python3 make_logo.py -o logo.png -p 1         # one image pixel per art pixel
"""
import argparse
import math
from collections import Counter

import logo_trace as base

SIZE = base.SIZE
NFLAT = len(base.FLAT)
BG, CYAN, YELLOW = 0, 1, 2

# The ring, measured from the trace.
RING_X, RING_Y, RING_OUT = 622.0, 628.0, 592.0

# The sunset: a disc cut flat at the top, in even bands with even gaps.
SUN_X, SUN_Y, SUN_R, SUN_TOP = 617.0, 705.0, 505.0, 416.0
SUN_PITCH, SUN_GAP, SUN_MARGIN = 88.0, 16.0, 14.0
SUN_BANDS = [(0xDD, 0x0E, 0xBA), (0xFB, 0x3A, 0x72), (0xFF, 0x73, 0x52), (0xFB, 0x4D, 0x75),
             (0xB8, 0x06, 0xCD), (0x8E, 0x03, 0xDE), (0x4F, 0x02, 0xA8)]

# The box the ark sits in (left, right, top, bottom).
ARK_BOX = (200.0, 1015.0, 520.0, 1010.0)

# The cabin's three windows, measured from the trace.
WINDOWS_X, WINDOWS_Y, WINDOW_SIZE, WINDOW_PITCH = 408.0, 725.0, 44.0, 85.0

# The Q's tail: a bar from the ring outwards, towards the bottom right corner.
TAIL_FROM = (1030.0, 1036.0)
TAIL_TO = (1168.0, 1174.0)
TAIL_WIDTH = 30.0       # a little heavier than the ring, so it reads at small sizes
TAIL_GAP = 20.0         # dark gap that keeps the tail apart from the waves

# Near-identical paints in the trace, folded into one each.
LINE_BIAS = 1.7
MERGE = {10: CYAN, 13: CYAN, 21: YELLOW, 6: 4, 16: 4, 18: 4, 17: 3, 24: 3, 12: 9, 20: 19}


def paint_map():
    """The trace as rows of paint numbers, one per pixel."""
    out = []
    for repeat, runs in base.rows():
        line = []
        for length, paint in runs:
            line += [paint] * length
        out += [line] * repeat
    return out


def thin_paints(pixels):
    """Paints drawn as thin lines in the trace (under 30 pixels thick on average)."""
    area, edge = Counter(), Counter()
    for y in range(0, SIZE, 2):
        row, below = pixels[y], pixels[min(y + 2, SIZE - 1)]
        for x in range(0, SIZE - 2, 2):
            paint = MERGE.get(row[x], row[x])
            area[paint] += 1
            if MERGE.get(row[x + 2], row[x + 2]) != paint:
                edge[paint] += 1
            if MERGE.get(below[x], below[x]) != paint:
                edge[paint] += 1
    thin = {p for p in area if p != BG and edge[p] and 4 * area[p] / edge[p] < 30}
    # The ark's outline shares its yellow with the bolt, and its lower part is a shaded
    # yellow-to-orange paint: count every yellow and orange paint as an outline too.
    thin.add(YELLOW)
    for i, shape in enumerate(base.SHADED):
        red, green, blue = base.shade(shape, shape[0], shape[1])
        if red > 200 and green > 110 and blue < 100:
            thin.add(NFLAT + i)
    return thin


def to_grid(pixels, n):
    """One paint per cell of an n x n grid: the paint covering most of the cell.

    Thin outlines count extra, so a thin line is not lost between two cells.
    """
    edge = [round(i * SIZE / n) for i in range(n + 1)]
    thin = thin_paints(pixels)
    grid = []
    for gy in range(n):
        rows = pixels[edge[gy]:edge[gy + 1]]
        line = []
        for gx in range(n):
            count = Counter()
            for row in rows:
                count.update(row[edge[gx]:edge[gx + 1]])
            merged = Counter()
            for paint, amount in count.items():
                paint = MERGE.get(paint, paint)
                merged[paint] += amount * (LINE_BIAS if paint in thin else 1)
            line.append(merged.most_common(1)[0][0])
        grid.append(line)
    return grid


def neighbours(n, x, y):
    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        if 0 <= x + dx < n and 0 <= y + dy < n:
            yield x + dx, y + dy


def remove_specks(grid, smallest):
    """Give any patch of fewer than `smallest` cells to the paint that surrounds it most."""
    n = len(grid)
    seen = [[False] * n for _ in range(n)]
    for y in range(n):
        for x in range(n):
            if seen[y][x]:
                continue
            paint = grid[y][x]
            patch, stack, border = [], [(x, y)], Counter()
            seen[y][x] = True
            while stack:
                cx, cy = stack.pop()
                patch.append((cx, cy))
                for nx, ny in neighbours(n, cx, cy):
                    if grid[ny][nx] != paint:
                        border[grid[ny][nx]] += 1
                    elif not seen[ny][nx]:
                        seen[ny][nx] = True
                        stack.append((nx, ny))
            if len(patch) < smallest and border:
                fill = border.most_common(1)[0][0]
                for cx, cy in patch:
                    grid[cy][cx] = fill


def remove_notches(grid):
    """A cell with at least three of its four neighbours in one other paint takes that paint."""
    n = len(grid)
    for _ in range(3):
        changes = []
        for y in range(1, n - 1):
            for x in range(1, n - 1):
                count = Counter(grid[ny][nx] for nx, ny in neighbours(n, x, y))
                paint, votes = count.most_common(1)[0]
                if paint != grid[y][x] and votes >= 3:
                    changes.append((x, y, paint))
        if not changes:
            break
        for x, y, paint in changes:
            grid[y][x] = paint


def remove_spurs(grid):
    """A single cell of a sunset or hull band that sticks out of its band joins what surrounds it."""
    n = len(grid)
    changes = []
    for y in range(1, n - 1):
        for x in range(1, n - 1):
            paint = grid[y][x]
            if paint < NFLAT:
                continue
            around = [grid[ny][nx] for nx, ny in neighbours(n, x, y)]
            if around.count(paint) <= 1 and grid[y][x - 1] != paint and grid[y][x + 1] != paint:
                others = Counter(p for p in around if p != paint)
                changes.append((x, y, others.most_common(1)[0][0]))
    for x, y, paint in changes:
        grid[y][x] = paint


def redraw_ring(grid, cell):
    """Replace the traced ring with a true circle of even weight (at least two art pixels)."""
    n = len(grid)
    outer = RING_OUT + 2
    inner = outer - max(2, round(32 / cell)) * cell   # about the traced ring's weight
    for gy in range(n):
        for gx in range(n):
            r = math.hypot((gx + 0.5) * cell - RING_X, (gy + 0.5) * cell - RING_Y)
            if inner <= r <= outer:
                grid[gy][gx] = CYAN
            elif r > outer or (r > RING_OUT - 42 and grid[gy][gx] == CYAN):
                grid[gy][gx] = BG


def redraw_windows(grid, cell):
    """Three equal square windows, evenly spaced."""
    x0, y0 = round(WINDOWS_X / cell), round(WINDOWS_Y / cell)
    size, pitch = round(WINDOW_SIZE / cell), round(WINDOW_PITCH / cell)
    for gy in range(y0 - 1, y0 + size + 1):
        for gx in range(x0 - 1, x0 + 2 * pitch + size + 1):
            if grid[gy][gx] == YELLOW:
                grid[gy][gx] = BG
    for i in range(3):
        for gy in range(y0, y0 + size):
            for gx in range(x0 + i * pitch, x0 + i * pitch + size):
                grid[gy][gx] = YELLOW


def simplify(grid, cell):
    """Rebuild the sunset as even flat bands and clear every leftover patch around it.

    The sky is every cell reachable from the sunset's outer edge without crossing a drawn
    shape (ring, clouds, bolt, ark, waves). Inside it, the sun disc gets clean bands, with
    a dark margin kept around the drawn shapes; the rest of the sky becomes plain background.
    """
    n = len(grid)
    top, bottom = round(SUN_TOP / cell), round(1000 / cell)
    left, right = round(200 / cell), round(1010 / cell)
    sky_paints = {BG}
    for gy in range(top, bottom):
        for gx in list(range(left)) + list(range(right, n)):
            if grid[gy][gx] not in (CYAN, 3):
                sky_paints.add(grid[gy][gx])
    sky = [[False] * n for _ in range(n)]
    stack = [(gx, gy) for gy in range(top, bottom) for gx in (0, n - 1)]
    stack += [(n // 2, round(100 / cell))]
    for gx, gy in stack:
        sky[gy][gx] = True
    while stack:
        cx, cy = stack.pop()
        for nx, ny in neighbours(n, cx, cy):
            if not sky[ny][nx] and grid[ny][nx] in sky_paints:
                sky[ny][nx] = True
                stack.append((nx, ny))
    # The ark is not sky, even where its outline has a gap: a cell with ark paint on both
    # sides in its row and both sides in its column, inside the ark's box, is ark interior.
    x0, x1, y0, y1 = (round(v / cell) for v in ARK_BOX)

    def ark(gx, gy):
        paint = grid[gy][gx]
        return paint not in sky_paints and paint not in (CYAN, 3)

    row_span, col_span = {}, {}
    for gy in range(y0, y1):
        hits = [gx for gx in range(x0, x1) if ark(gx, gy)]
        if hits:
            row_span[gy] = (hits[0], hits[-1])
    for gx in range(x0, x1):
        hits = [gy for gy in range(y0, y1) if ark(gx, gy)]
        if hits:
            col_span[gx] = (hits[0], hits[-1])
    for gy, (a, b) in row_span.items():
        for gx in range(a, b + 1):
            if gx in col_span and col_span[gx][0] <= gy <= col_span[gx][1] and sky[gy][gx]:
                sky[gy][gx] = False
                grid[gy][gx] = BG
    margin = max(1, round(SUN_MARGIN / cell))
    pitch, gap = round(SUN_PITCH / cell), max(1, round(SUN_GAP / cell))
    changes = []
    for gy in range(n):
        for gx in range(n):
            if not sky[gy][gx]:
                continue
            paint = BG
            band, offset = divmod(gy - top, pitch)
            x, y = (gx + 0.5) * cell, (gy + 0.5) * cell
            if (gy >= top and band < len(SUN_BANDS) and offset < pitch - gap
                    and math.hypot(x - SUN_X, y - SUN_Y) <= SUN_R):
                clear = all(sky[ny][nx]
                            for ny in range(max(0, gy - margin), min(n, gy + margin + 1))
                            for nx in range(max(0, gx - margin), min(n, gx + margin + 1)))
                if clear:
                    paint = SUN_BANDS[band]
            changes.append((gx, gy, paint))
    for gx, gy, paint in changes:
        grid[gy][gx] = paint


def add_tail(grid, cell):
    """Turn the ring into a Q: clear a gap around the tail inside the ring, then draw the tail."""
    n = len(grid)
    ax, ay = TAIL_FROM
    bx, by = TAIL_TO
    length2 = (bx - ax) ** 2 + (by - ay) ** 2
    for gy in range(n):
        for gx in range(n):
            x, y = (gx + 0.5) * cell, (gy + 0.5) * cell
            t = ((x - ax) * (bx - ax) + (y - ay) * (by - ay)) / length2
            t = 0.0 if t < 0 else 1.0 if t > 1 else t
            px, py = ax + t * (bx - ax), ay + t * (by - ay)
            # Square ends and stepped sides: measure with the larger of the two offsets.
            reach = max(abs(x - px), abs(y - py))
            if reach <= TAIL_WIDTH / 2:
                grid[gy][gx] = CYAN
            elif reach <= TAIL_WIDTH / 2 + TAIL_GAP:
                inside = (x - RING_X) ** 2 + (y - RING_Y) ** 2 < (RING_OUT - 30) ** 2
                if inside:
                    grid[gy][gx] = BG


def colours(grid, cell):
    """Rows of RGB triples, one per cell. Shaded shapes become flat bands, one shade per row."""
    flat = [((c >> 16) & 255, (c >> 8) & 255, c & 255) for c in base.FLAT]
    n = len(grid)
    out = []
    for gy in range(n):
        y = (gy + 0.5) * cell
        spans = {}
        for gx, paint in enumerate(grid[gy]):
            if not isinstance(paint, tuple) and paint >= NFLAT:
                lo, hi = spans.get(paint, (gx, gx))
                spans[paint] = (min(lo, gx), max(hi, gx))
        banded = {p: tuple(base.shade(base.SHADED[p - NFLAT], (lo + hi + 1) * cell / 2, y))
                  for p, (lo, hi) in spans.items()}
        out.append([p if isinstance(p, tuple) else flat[p] if p < NFLAT else banded[p] for p in grid[gy]])
    return out


def render(n=156, pixel=8, tail=False):
    """The picture as rows of RGB bytes: n x n art pixels, each drawn pixel x pixel."""
    cell = SIZE / n
    grid = to_grid(paint_map(), n)
    remove_specks(grid, 3)
    remove_notches(grid)
    remove_spurs(grid)
    redraw_ring(grid, cell)
    redraw_windows(grid, cell)
    simplify(grid, cell)
    remove_specks(grid, round(700 / (cell * cell)))
    if tail:
        add_tail(grid, cell)
    picture = []
    for row in colours(grid, cell):
        line = b"".join(bytes(c) * pixel for c in row)
        picture.extend([line] * pixel)
    return picture


def main():
    parser = argparse.ArgumentParser(description="Draw the logo on an even grid, optionally with a Q for the ring.")
    parser.add_argument("-o", "--out", default="logo.png", help="file to write (default: logo.png)")
    parser.add_argument("-g", "--grid", type=int, default=156,
                        help="art pixels across and down (default: 156)")
    parser.add_argument("-p", "--pixel", type=int, default=8,
                        help="size each art pixel is drawn at (default: 8)")
    parser.add_argument("-q", "--tail", action="store_true",
                        help="add a tail to the ring, so it reads as a Q")
    args = parser.parse_args()
    picture = render(args.grid, args.pixel, args.tail)
    base.write_png(args.out, picture)
    print("%s: %d x %d" % (args.out, len(picture[0]) // 3, len(picture)))


if __name__ == "__main__":
    main()
