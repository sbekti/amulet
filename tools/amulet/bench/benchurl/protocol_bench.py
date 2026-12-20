"""bench://HOST:PORT: pyserial's socket:// with a real in_waiting, for the bench server.

pyserial's socket handler reports at most one waiting byte, and pytest-embedded reads with read_all() every 50 ms, so
it would get 20 bytes a second. FIONREAD gives the bytes the socket holds.
"""
import fcntl
import struct
import termios

from serial import PortNotOpenError
from serial.urlhandler import protocol_socket


class Serial(protocol_socket.Serial):
    def from_url(self, url):
        return super().from_url(url.replace("bench://", "socket://", 1))

    @property
    def in_waiting(self):
        if not self.is_open:
            raise PortNotOpenError()
        return struct.unpack("i", fcntl.ioctl(self._socket, termios.FIONREAD, b"\0" * 4))[0]
