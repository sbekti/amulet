"""The bench host's end of the USB link: the board's console on this process's input and output.

bridge.py sends this text over SSH and the host's own Python runs it, so nothing is saved there: standard library only.
A reset can take the board off USB for a moment. The pipe waits for it to come back, and ends when its input does.
"""
import fcntl
import glob
import os
import select
import sys
import termios
import tty

BOARD = "/dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_*"
NO_BOARD = b"\r\n@error the board isn't on USB\r\n"   # the answer to what can't reach it


def find_board(pattern=BOARD):
    """The board's port, by a link that follows it when a reset gives it another number. Never a guess between two."""
    ports = glob.glob(pattern)
    if len(ports) != 1:
        raise OSError(f"{len(ports)} ESP32-S3 boards on USB, not 1")
    return ports[0]


def open_board(pattern=BOARD):
    """The board's port, or None, with everyone else kept off it. Closing it leaves DTR alone: that can reset the chip."""
    try:
        port = os.open(find_board(pattern), os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    except OSError:
        return None
    try:
        fcntl.flock(port, fcntl.LOCK_EX | fcntl.LOCK_NB)   # esptool's
        fcntl.ioctl(port, termios.TIOCEXCL)
        tty.setraw(port)
        attrs = termios.tcgetattr(port)
        attrs[2] = attrs[2] & ~termios.HUPCL | termios.CLOCAL | termios.CREAD
        termios.tcsetattr(port, termios.TCSANOW, attrs)
        os.set_blocking(port, True)
    except (OSError, termios.error):
        os.close(port)
        return None
    return port


def send(fd, data):
    while data:
        data = data[os.write(fd, data):]


def main(pattern=BOARD):
    send(1, b"AMULET/1\n")
    port = None
    while True:
        port = open_board(pattern) if port is None else port
        ready = select.select([0] if port is None else [0, port], [], [], 0.2 if port is None else None)[0]
        try:
            if port in ready:
                data = os.read(port, 65536)
                if not data:
                    raise OSError("the board went away")
                send(1, data)
            if 0 in ready:
                line = os.read(0, 4096)
                if not line:
                    return
                send(port, line) if port is not None else send(1, NO_BOARD)
        except BrokenPipeError:
            return
        except OSError:
            os.close(port)
            port = None


if __name__ == "__main__":
    main(*sys.argv[1:])
