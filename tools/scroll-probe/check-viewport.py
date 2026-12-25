#!/usr/bin/env python3
"""Offline cross-run evidence for UI review. Requires Pillow. Never promotes a capture."""
import argparse
import hashlib
import json
from pathlib import Path

from PIL import Image


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def load(path, size):
    with Image.open(path) as image:
        require(image.format == 'PNG' and image.size == size, 'wrong PNG dimensions')
        return image.convert('RGBA')


def check(candidate, reference):
    """Require independent endpoint images AND a gap-free replay of all rows."""
    report = json.loads(candidate.with_suffix('.json').read_text())
    require(report['status'] == 'candidate' and report['scope'] == 'root_document',
            'no document candidate')
    scale = report['dpr']
    width = report['width'] * scale
    height = report['height'] * scale
    view = report['view'] * scale
    require(scale in (1, 2) and 0 < view < height and width > 0
            and width * height <= 64 * 1024 * 1024, 'invalid dimensions')
    image = load(candidate, (width, height))

    def compare(path, y):
        frame = load(path, (width, view))
        band = image.crop((0, y, width, y + view))
        require(frame.tobytes() == band.tobytes(), f'pixel mismatch at offset {y} in {path.name}')

    compare(candidate.with_name(candidate.stem + '-first.png'), 0)
    compare(candidate.with_name(candidate.stem + '-last.png'), height - view)
    trial = json.loads(reference.read_text())
    frames = trial['frames']
    require(not trial.get('reason') and 2 <= len(frames) <= 33, 'incomplete reference run')
    previous = 0
    for index, frame in enumerate(frames):
        require(frame['id'] and frame['id'] == frames[0]['id'] and frame['missing'] == 0,
                'changed document or missing resources')
        require((frame['width'], frame['view'], frame['h'], frame['dpr']) ==
                (report['width'], report['view'], report['height'], scale), 'changed layout')
        top = frame['y'] * scale
        require(top == int(top) and 0 <= top <= height - view, 'invalid offset')
        require(top == 0 if index == 0 else 0 < 2 * (top - previous) < view,
                'missing start, discontinuity or insufficient overlap')
        compare(reference.with_name(f'{reference.stem}-{index}.png'), int(top))
        previous = top
    require(previous + view == height, 'missing bottom')
    return dict(sha256=hashlib.sha256(candidate.read_bytes()).hexdigest(),
                referenceFrames=len(frames), exactRows=height, endpointMatches=2)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('reference', type=Path)
    args = parser.parse_args()
    try:
        print(json.dumps(check(args.candidate, args.reference)))
    except (ValueError, KeyError, TypeError, OSError) as error:
        parser.exit(1, f'Unverified: {error}\n')
