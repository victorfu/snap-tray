#!/usr/bin/python3
"""One-shot development bridge for macOS. Chrome only relays measurements."""
import json
import os
from pathlib import Path
import re
import select
import socket
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
PROBE = ROOT / 'build/scroll-release/SnapTrayScrollProbe'
NAME = 'org.snaptray.scroll_probe'
BRIDGE = ROOT / 'build/scroll-bridge'
ADDRESS = str(BRIDGE / 'session.sock')


def send(writer, message):
    data = json.dumps(message).encode()
    writer.write(struct.pack('=I', len(data)) + data)
    writer.flush()


def receive(reader):
    header = reader.read(4)
    if len(header) != 4:
        raise EOFError
    size, = struct.unpack('=I', header)
    if not 0 < size <= 2048:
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
    if receive(reader) != {'start': True}:
        return
    with socket.socket(socket.AF_UNIX) as connection:
        connection.settimeout(60)
        connection.connect(ADDRESS)
        with connection.makefile('rwb') as channel:
            send(channel, {'pid': os.getppid()})
            while True:
                message = receive(channel)
                send(writer, message)
                if 'request' not in message:
                    return
                send(channel, receive(reader))


def capture(connection):
    connection.settimeout(2)
    with connection.makefile('rwb') as channel:
        pid = receive(channel).get('pid')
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


def listen():
    os.umask(0o077)
    BRIDGE.mkdir(mode=0o700, exist_ok=True)
    info = BRIDGE.lstat()
    if BRIDGE.is_symlink() or info.st_uid != os.getuid() or info.st_mode & 0o077:
        raise ValueError('private bridge directory required')
    with socket.socket(socket.AF_UNIX) as listener:
        listener.bind(ADDRESS)
        try:
            listener.listen(1)
            listener.settimeout(60)
            print('Waiting for one Chrome action for up to 60 seconds', flush=True)
            connection, _ = listener.accept()
            with connection:
                return capture(connection)
        finally:
            os.unlink(ADDRESS)


if __name__ == '__main__':
    try:
        if sys.argv[1:] == ['--listen']:
            sys.exit(0 if listen() else 3)
        elif len(sys.argv) == 3 and sys.argv[1] == '--manifest' and re.fullmatch('[a-p]{32}', sys.argv[2]):
            print(json.dumps(dict(name=NAME, description='SnapTray local scroll measurement',
                                  type='stdio', path=str(Path(__file__).resolve()),
                                  allowed_origins=['chrome-extension://' + sys.argv[2] + '/'])))
        elif len(sys.argv) >= 2 and re.fullmatch('chrome-extension://[a-p]{32}/', sys.argv[1]):
            relay()
        else:
            sys.exit('Expected --listen, --manifest EXTENSION_ID or a Chrome native host launch')
    except (OSError, ValueError, EOFError) as error:
        sys.exit('Scroll probe disconnected or unavailable: ' + repr(error))
