"""Offline EVB server fixture, using python-can virtual and can-isotp; author: binbina."""

from contextlib import contextmanager
from threading import Event, Thread
from typing import Callable, Iterator
from uuid import uuid4
import struct
import zlib

import can

from boot_protocol import Guard, Timing, make_stack, REQUEST_ID, RESPONSE_ID
from firmware_image import APP_START, CAPACITY


class SimulatedEcu:
    def __init__(self) -> None:
        self.gate = True
        self.valid = False
        self.running_app = False
        self.state = 0
        self.sequence = 1
        self.expected = 0
        self.data = bytearray()

    def request(self, pdu: bytes) -> list[bytes]:
        sid = pdu[0]
        if pdu == b"\x22\xf1\x89":
            role = 0xA0 if self.running_app else 0xB0
            return [bytes([0x62, 0xf1, 0x89, role, 1, 0, 0])]
        if pdu == b"\x22\xf1\xa0" and not self.running_app:
            return [bytes([0x62, 0xf1, 0xa0, self.gate, self.valid, self.state])]
        if sid == 0x22:
            return [b"\x7f\x22\x31"]
        if self.running_app and self.gate and pdu == bytes.fromhex("10 02"):
            self.running_app = False
            self.state = 1
            return [bytes.fromhex("7F 10 78"), bytes.fromhex("50 02 00 32 01 F4")]
        if self.running_app or not self.gate:
            return [bytes([0x7f, sid, 0x22])]
        if pdu == b"\x10\x02" and self.state in (0, 1, 5, 6):
            self.state = 1
            return [b"\x50\x02\x00\x32\x01\xf4"]
        if pdu == bytes.fromhex("11 01") and self.state == 5 and self.valid:
            self.running_app = True
            self.state = 0
            return [bytes.fromhex("51 01")]
        if sid == 0x34 and self.state == 1 and len(pdu) == 11 and pdu[1:3] == b"\x00\x44":
            address, length = struct.unpack(">II", pdu[3:])
            if address != APP_START or not 16 <= length <= CAPACITY or length % 8:
                return [bytes([0x7f, sid, 0x31])]
            self.state, self.expected, self.sequence, self.valid = 3, length, 1, False
            self.data.clear()
            return [b"\x7f\x34\x78", b"\x74\x20\x01\x02"]
        if sid == 0x36 and self.state == 3 and 10 <= len(pdu) <= 258 and (len(pdu) - 2) % 8 == 0:
            if pdu[1] != self.sequence:
                return [b"\x7f\x36\x73"]
            if len(pdu) - 2 != min(256, self.expected - len(self.data)):
                return [b"\x7f\x36\x31"]
            self.data.extend(pdu[2:])
            self.sequence = (self.sequence + 1) & 0xff
            return [bytes([0x76, pdu[1]])]
        if sid == 0x37 and self.state == 3 and len(pdu) == 5 and len(self.data) == self.expected:
            if int.from_bytes(pdu[1:], "big") != zlib.crc32(self.data):
                self.state = 6
                return [b"\x7f\x37\x78", b"\x7f\x37\x72"]
            self.state, self.valid = 5, True
            return [b"\x7f\x37\x78", b"\x77"]
        return [bytes([0x7f, sid, 0x24])]


@contextmanager
def virtual_peer(handler: Callable[[bytes], list[bytes]], *, tx_id: int = REQUEST_ID,
                 rx_id: int = RESPONSE_ID) -> Iterator[can.BusABC]:
    channel = "ufm-boot-" + uuid4().hex
    stop = Event()
    guard = Guard(stop)
    timing = Timing()
    with can.Bus(interface="virtual", channel=channel, ignore_config=True) as server:
        with can.Bus(interface="virtual", channel=channel, ignore_config=True) as tester:
            stack = make_stack(server, guard, timing, server=True, tx_id=tx_id, rx_id=rx_id)

            def serve() -> None:
                try:
                    while not stop.is_set():
                        request = stack.recv(block=True, timeout=0.05)
                        if request is not None:
                            for reply in handler(bytes(request)):
                                if stop.is_set():
                                    break
                                stack.send(reply, send_timeout=timing.send)
                except Exception as error:
                    if not stop.is_set():
                        guard.fail(error)
            stack.start()
            thread = Thread(target=serve, daemon=True)
            thread.start()
            try:
                yield tester
            finally:
                stop.set()
                stack.stop()
                thread.join(timeout=timing.send + 1)
                if thread.is_alive():
                    raise RuntimeError("offline ECU did not stop")
