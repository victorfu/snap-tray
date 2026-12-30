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
    return dict(offsets=offsets, trims=[v[1:] for v in geometry], steps=steps,
                inputs=len(inputs) if inputs else len(joins), join_steps=joins)


def intersection(offset, height, total, top=0, bottom=0):
    """Clean viewport rows that also belong to the delivered segment."""
    start, stop = max(top, -offset), min(height - bottom, total - offset)
    if start >= stop:
        raise ValueError("viewport outside exported segment")
    return start, stop
