"""Run against a PT_TUI executable with a temporary data directory and dummy audio."""
import fcntl
import json
import os
from pathlib import Path
import pty
import select
import struct
import sys
import tempfile
import termios
import time


def resize(fd, cols, rows):
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))


def receive(fd, marker, timeout=3):
    deadline = time.monotonic() + timeout
    data = bytearray()
    while marker not in data:
        remaining = deadline - time.monotonic()
        assert remaining > 0 and select.select([fd], [], [], remaining)[0], bytes(data[-250:])
        chunk = os.read(fd, 65536)
        assert chunk, "terminal closed"
        data.extend(chunk)
    return data


def check_terminal(binary, home):
    keys = {"DPAD_UP": ["Up"], "DPAD_DOWN": ["Down"], "DPAD_LEFT": ["Left"],
            "DPAD_RIGHT": ["Right"], "A": ["a"], "B": ["s"], "L": ["q"],
            "R": ["w"], "SELECT": ["Left Ctrl", "Tab"], "START": ["Space"]}
    (home / "config.json").write_text(json.dumps({"keyboard": keys}))
    pid, fd = pty.fork()
    if pid == 0:
        os.environ.update(POCKETTRACKER_HOME=str(home), SDL_AUDIODRIVER="dummy",
                          PT_TUI_BLOCKS="0", POCKETTRACKER_QUIT_AFTER_MS="10000")
        os.execv(binary, [binary])
    try:
        resize(fd, 80, 24)
        original = termios.tcgetattr(fd)
        receive(fd, b"TOP PANEL")
        time.sleep(.4)
        os.write(fd, b"a")
        receive(fd, b"SONG")
        # Let the terminal synthesize key-up before the next independent gesture.
        time.sleep(.25)
        resize(fd, 110, 32)
        frame = receive(fd, b"SONG")
        assert b"\x1b[2J" in frame
        os.write(fd, b"\x1b[B")
        receive(fd, b"\x1b[7m")
        os.write(fd, b"a")
        time.sleep(.3)
        os.write(fd, b"w\x1bOC")
        receive(fd, b"CHAIN")
        os.write(fd, b"\x1b[21~")
        receive(fd, b"\x1b[?1049l")
        assert os.waitpid(pid, 0)[1] == 0
        pid = None
        assert termios.tcgetattr(fd) == original
    finally:
        os.close(fd)
        if pid:
            os.waitpid(pid, 0)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        check_terminal(sys.argv[1], Path(folder))
