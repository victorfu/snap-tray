"""Read capture-order geometry independently of exported height."""
import re


def motion(log, rows):
    def records(key, count):
        pattern = key + r" (\d+)" * count
        values = [tuple(map(int, m.groups())) for m in re.finditer(pattern, log)]
        if len(values) != log.count(key):
            raise ValueError(f"malformed {key}")
        return values

    geometry = records("SCROLL_TEST_GEOMETRY", 3)
    inputs = records("SCROLL_TEST_INPUT", 2)
    moves = records("SCROLL_TEST_MOVE", 2)
    timings = records("SCROLL_TEST_SETTLE", 2)
    if (geometry or "SCROLL_TEST_OVERLAY" in log) and len(rows) > 1 and not inputs:
        raise ValueError("missing native inputs")
    if inputs and len(timings) != len(moves):
        raise ValueError("missing per-input settle timings")
    if not geometry and not inputs and not moves:
        # Older exact-only evidence has one input per accepted join.
        geometry = [(row - rows[0], 0, 0) for row in rows]
    if len(geometry) != len(rows) or (geometry and geometry[0] != (0, 0, 0)):
        raise ValueError("missing capture geometry")
    for row, (offset, lead, tail) in zip(rows, geometry):
        if row != rows[0] + offset - lead - tail or lead + tail >= rows[0]:
            raise ValueError("invalid trim or output height")
    offsets = [v[0] for v in geometry]
    joins = [b - a for a, b in zip(offsets, offsets[1:])]
    if any(step <= 0 for step in joins) or any(a >= b for a, b in zip(rows, rows[1:])):
        raise ValueError("invalid travel")
    if any(index != i or limit == 0 for i, (index, limit) in enumerate(inputs, 1)):
        raise ValueError("invalid input sequence")
    # A stop can leave only the final dispatched input without a settled
    # observation. Never let later movement compensate for an overrun.
    if len(inputs) - len(moves) not in (0, 1):
        raise ValueError("unmatched native inputs")
    for (index, step), (request, limit) in zip(moves, inputs):
        if index != request or not 0 < step <= limit:
            raise ValueError("invalid measured displacement")
    steps = [step for _, step in moves]
    if inputs:
        seen = {0}
        distance = 0
        for step in steps:
            distance += step
            seen.add(distance)
        if any(offset not in seen for offset in offsets):
            raise ValueError("missing measured displacement")
    else:
        steps = joins
    return dict(offsets=offsets, timings=timings, trims=[v[1:] for v in geometry], steps=steps,
                inputs=len(inputs) if inputs else len(joins), join_steps=joins)


def intersection(offset, height, total, top=0, bottom=0):
    """Clean viewport rows that also belong to the delivered segment."""
    start, stop = max(top, -offset), min(height - bottom, total - offset)
    if start >= stop:
        raise ValueError("viewport outside exported segment")
    return start, stop


class OverlayEvidence:
    """Fixed viewport exclusions cannot certify any output pixel by themselves."""

    def __init__(self, log, width, height, total, up=False):
        self.width = width
        key = "SCROLL_TEST_OVERLAY"
        entries = re.findall(key + r" (\d+) (\d+) (\d+) (\d+)", log)
        if len(entries) != log.count(key):
            raise ValueError("malformed overlay evidence")
        self.captured = set()
        self.desktop = set()
        for values in entries:
            x, y, w, h = map(int, values)
            if not w or not h or x + w > width or y + h > height:
                raise ValueError("invalid overlay bounds")
            self.captured.add((x, y, x + w, y + h))
            if up:
                y = height - y - h
            self.desktop.add((x, y, x + w, y + h))

        # One representative column per span with identical visibility.
        edges = {x for left, _, right, _ in self.desktop for x in (left, right)}
        self.gaps = {x: [(0, total)] for x in edges
                     if any(left <= x < right for left, _, right, _ in self.desktop)}

    def exclude(self, image, captured=False):
        for box in self.captured if captured else self.desktop:
            image.paste(0, box)

    def observe(self, offset, start, stop):
        """Credit only the visible part of an independent desktop frame."""
        for x, gaps in self.gaps.items():
            visible = [(start + offset, stop + offset)]
            for left, top, right, bottom in self.desktop:
                if left <= x < right:
                    visible = self.subtract(visible, top + offset, bottom + offset)
            for first, last in visible:
                gaps = self.subtract(gaps, first, last)
            self.gaps[x] = gaps

    @staticmethod
    def subtract(ranges, first, last):
        remaining = []
        for begin, end in ranges:
            if begin < first:
                remaining.append((begin, min(end, first)))
            if end > last:
                remaining.append((max(begin, last), end))
        return remaining

    def require_coverage(self):
        if any(self.gaps.values()):
            raise ValueError("missing independent coverage under overlay")

    def motion_columns(self):
        # An overlay must not participate in estimating reference travel.
        spans = [(0, self.width)]
        for left, _, right, _ in self.desktop:
            spans = self.subtract(spans, left, right)
        if not spans:
            raise ValueError("no unobstructed reference columns")
        return max(spans, key=lambda span: span[1] - span[0])
