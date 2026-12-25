#!/usr/bin/python3
"""One-shot development bridge for macOS. Chrome relays geometry, CDP or visible viewport evidence."""
import base64
import fcntl
import json
import os
from pathlib import Path
import re
import select
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib

ROOT = Path(__file__).resolve().parents[2]
PROBE = ROOT / 'build/scroll-release/SnapTrayScrollProbe'
NAME = 'org.snaptray.scroll_probe'
BRIDGE = ROOT / 'build/scroll-bridge'
ADDRESS = str(BRIDGE / 'session.sock')
CHUNK = 256 * 1024
LIMIT = 64 * 1024 * 1024


def send(writer, message):
    data = json.dumps(message).encode()
    writer.write(struct.pack('=I', len(data)) + data)
    writer.flush()


def receive(reader, limit=2048):
    header = reader.read(4)
    if len(header) != 4:
        raise EOFError
    size, = struct.unpack('=I', header)
    if not 0 < size <= limit:
        raise ValueError('invalid message size')
    data = reader.read(size)
    if len(data) != size:
        raise EOFError
    message = json.loads(data)
    if not isinstance(message, dict):
        raise ValueError('invalid message')
    return message


def relay():
    # Native Messaging runs under Chrome. Never launch the probe here.
    reader, writer = sys.stdin.buffer, sys.stdout.buffer
    start = receive(reader)
    if start == {'start': 'cdp'}:
        mode = 'cdp'
    elif start == {'start': 'viewport'}:
        mode = 'viewport'
    elif start == {'start': True}:
        mode = 'geometry'
    else:
        return
    with socket.socket(socket.AF_UNIX) as connection:
        connection.settimeout(60)
        connection.connect(ADDRESS)
        with connection.makefile('rwb') as channel:
            send(channel, {'pid': os.getppid(), 'mode': mode})
            while True:
                message = receive(channel)
                send(writer, message)
                if 'request' not in message:
                    return
                limit = CHUNK + 2048 if mode != 'geometry' and message['request'] == 'chunk' else 2048
                send(channel, receive(reader, limit))


def capture(connection):
    connection.settimeout(2)
    with connection.makefile('rwb') as channel:
        hello = receive(channel)
        pid = hello.get('pid')
        if hello.get('mode') != 'geometry':
            raise ValueError('wrong capture mode')
        if type(pid) is not int or pid <= 0:
            raise ValueError('missing browser identity')
        directory = Path(tempfile.mkdtemp(prefix='scroll-', dir=ROOT / 'build'))
        print('Move the pointer over the test page. Output directory', directory, flush=True)
        args = [str(PROBE), 'measure', '--delay', '5', '--attempts', '6', '--chrome-geometry',
                '--chrome-native', '--auto-capture', '--adaptive-step', '--interval', '0',
                '--content-output', 'page.png']
        with (directory / 'result.json').open('xb') as report:
            with subprocess.Popen(args, cwd=directory, stdin=subprocess.PIPE, stdout=report,
                                  stderr=subprocess.PIPE, bufsize=0) as probe:
                try:
                    while True:
                        ready, _, _ = select.select([probe.stderr, connection], [], [])
                        if connection in ready:
                            raise EOFError
                        line = probe.stderr.readline()
                        if not line:
                            break
                        if not line.startswith(b'chrome-geometry '):
                            continue
                        request = line.decode().split()[1]
                        send(channel, {'request': request})
                        sample = receive(channel)
                        if sample.get('request') != request:
                            raise ValueError('stale sample')
                        sample['pid'] = pid
                        probe.stdin.write(json.dumps(sample).encode() + b'\n')
                        probe.stdin.flush()
                    saved = probe.wait() == 0 and (directory / 'page.png').is_file()
                    send(channel, {'saved': saved})
                    return saved
                finally:
                    if probe.poll() is None:
                        probe.terminate()
                        try:
                            probe.wait(timeout=2)
                        except subprocess.TimeoutExpired:
                            probe.kill()


def verify_png(reader, width, height):
    # Chrome emits non-interlaced, eight-bit RGB or RGBA PNGs. Check
    # framing, CRCs and inflated row count without allocating a full raster.
    if reader.read(8) != b'\x89PNG\r\n\x1a\n':
        raise ValueError('signature')
    remaining = None
    decoder = zlib.decompressobj()
    while True:
        header = reader.read(8)
        if len(header) != 8:
            raise ValueError('truncated')
        size, kind = struct.unpack('>I4s', header)
        if size > LIMIT:
            raise ValueError('png_budget')
        data = reader.read(size)
        if len(data) != size or reader.read(4) != struct.pack('>I', zlib.crc32(data, zlib.crc32(kind))):
            raise ValueError('crc')
        if remaining is None:
            if kind != b'IHDR' or len(data) != 13 or data[:8] != struct.pack('>II', width, height):
                raise ValueError('dimensions')
            if data[8] != 8 or data[9] not in (2, 6) or any(data[10:]):
                raise ValueError('format')
            remaining = height * (1 + width * (3 if data[9] == 2 else 4))
        elif kind == b'IDAT':
            while data:
                remaining -= len(decoder.decompress(data, min(remaining + 1, 1024 * 1024)))
                if remaining < 0 or decoder.unused_data:
                    raise ValueError('inflated_size')
                data = decoder.unconsumed_tail
        elif kind == b'IEND':
            if size or remaining or not decoder.eof or reader.read(1):
                raise ValueError('incomplete')
            return
        elif kind == b'IHDR' or (kind[0] & 32) == 0:
            raise ValueError('unexpected_chunk')


def ask(channel, request, **options):
    send(channel, {'request': request, **options})
    reply = receive(channel, CHUNK + 2048 if request == 'chunk' else 2048)
    if reply.get('request') != request:
        raise ValueError('unexpected_reply')
    if 'error' in reply:
        reason = str(reply['error'])
        raise ValueError(reason if re.fullmatch('[a-z_]{1,40}', reason) else 'browser_error')
    return reply


def transfer(channel, directory, report, preload=False):
    viewport = report.get('engine') == 'viewport'
    metrics = ask(channel, 'measure', preload=preload)
    for key in ('width', 'height', 'view', 'originalView', 'dpr', 'chars', 'tiles', 'captureMs'):
        if type(metrics.get(key)) is not int:
            raise ValueError('invalid_geometry')
        report[key] = metrics[key]
    for key in (() if viewport else ('fixed', 'sticky', 'panes', 'preloaded')):
        if type(metrics.get(key)) is not int or not 0 <= metrics[key] <= 30000:
            raise ValueError('invalid_layout')
        report[key] = metrics[key]
    if not viewport and metrics['preloaded'] > (32 if preload else 0):
        raise ValueError('invalid_preload')
    width, height, scale = metrics['width'], metrics['height'], metrics['dpr']
    if not (0 < metrics['view'] < height and 0 < metrics['originalView'] < height
            and width > 0 and scale in (1, 2) and metrics['captureMs'] >= 0
            and width * height * scale * scale <= LIMIT and 0 < metrics['chars'] <= LIMIT
            and width * scale <= 16384 and height * scale <= 32767):
        raise ValueError('invalid_budget')
    # Reject a single-raster response for tall documents even if a stale
    # extension supplied a PNG with a valid header and matching dimensions.
    tiled = height * scale > 16384
    expected = 1 + (height * scale - 3072 + 1471) // 1472 if tiled else 1
    if viewport:
        step = metrics['view'] // 2 - 1
        if step <= 0 or metrics['view'] != metrics['originalView']:
            raise ValueError('invalid_view')
        expected = 1 + (height - metrics['view'] + step - 1) // step
        if expected > 33:
            raise ValueError('step_budget')
    if metrics['tiles'] != expected or ((viewport or tiled) and width * height * scale * scale > 48 * 1024 * 1024):
        raise ValueError('invalid_tiles')
    partial = directory / 'pending.png'
    try:
        with partial.open('xb+') as image:
            offset = 0
            while offset < metrics['chars']:
                reply = ask(channel, 'chunk')
                data = reply.get('chunk')
                if (reply.get('offset') != offset or not isinstance(data, str)
                        or len(data) != min(CHUNK, metrics['chars'] - offset)):
                    raise ValueError('invalid_chunk')
                image.write(base64.b64decode(data, validate=True))
                offset += len(data)
            image.seek(0)
            verify_png(image, width * scale, height * scale)
        if ask(channel, 'commit').get('ready') is not True:
            raise ValueError('endpoint_changed')
        partial.replace(directory / 'candidate.png')
    finally:
        if partial.exists():
            partial.unlink()


def capture_browser(connection, mode, preload=False):
    connection.settimeout(105 if mode == 'viewport' else 30)
    with connection.makefile('rwb') as channel:
        if receive(channel).get('mode') != mode:
            raise ValueError('wrong capture mode')
        directory = Path(tempfile.mkdtemp(prefix=mode + '-', dir=ROOT / 'build'))
        print('Output directory', directory, flush=True)
        report = {'engine': mode, 'scope': 'root_document', 'complete': False, 'status': 'rejected'}
        start = time.monotonic()
        try:
            transfer(channel, directory, report, preload)
            report['status'] = 'candidate'
        except (EOFError, OSError, ValueError, zlib.error) as error:
            report['reason'] = str(error) if isinstance(error, ValueError) else type(error).__name__
        finally:
            report['elapsedMs'] = round((time.monotonic() - start) * 1000)
            (directory / 'result.json').write_text(json.dumps(report) + '\n')
        saved = report['status'] == 'candidate'
        # A second click closes the port. Do not buffer a reply for a
        # disconnected peer (the file wrapper retries flush on close).
        if report.get('reason') != 'EOFError':
            send(channel, {'saved': saved})
        return saved


def terminate(signum, _frame):
    raise SystemExit(128 + signum)


def listen(mode='geometry', preload=False):
    signal.signal(signal.SIGTERM, terminate)
    os.umask(0o077)
    BRIDGE.mkdir(mode=0o700, exist_ok=True)
    info = BRIDGE.lstat()
    if BRIDGE.is_symlink() or info.st_uid != os.getuid() or info.st_mode & 0o077:
        raise ValueError('private bridge directory required')
    # Connecting to test liveness would consume the one-shot listener.
    with (BRIDGE / 'session.lock').open('a') as lock, socket.socket(socket.AF_UNIX) as listener:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        address = Path(ADDRESS)
        if not address.is_symlink() and address.is_socket():
            address.unlink()  # left by an interrupted invocation
        listener.bind(ADDRESS)
        try:
            listener.listen(1)
            listener.settimeout(60)
            print('Waiting for one Chrome action for up to 60 seconds', flush=True)
            connection, _ = listener.accept()
            with connection:
                if mode == 'geometry':
                    return capture(connection)
                return capture_browser(connection, mode, preload)
        finally:
            os.unlink(ADDRESS)


if __name__ == '__main__':
    try:
        if sys.argv[1:] in (['--listen-cdp'], ['--listen-cdp', '--preload-images']):
            sys.exit(0 if listen(mode='cdp', preload='--preload-images' in sys.argv) else 3)
        elif sys.argv[1:] == ['--listen-viewport']:
            sys.exit(0 if listen(mode='viewport') else 3)
        elif sys.argv[1:] == ['--listen']:
            sys.exit(0 if listen() else 3)
        elif len(sys.argv) == 3 and sys.argv[1] == '--manifest' and re.fullmatch('[a-p]{32}', sys.argv[2]):
            print(json.dumps(dict(name=NAME, description='SnapTray local scroll measurement',
                                  type='stdio', path=str(Path(__file__).resolve()),
                                  allowed_origins=['chrome-extension://' + sys.argv[2] + '/'])))
        elif len(sys.argv) >= 2 and re.fullmatch('chrome-extension://[a-p]{32}/', sys.argv[1]):
            relay()
        else:
            sys.exit('Expected --listen-viewport, --listen-cdp, --listen, --manifest EXTENSION_ID or a Chrome native host launch')
    except (OSError, ValueError, EOFError) as error:
        sys.exit('Scroll probe disconnected or unavailable: ' + repr(error))
