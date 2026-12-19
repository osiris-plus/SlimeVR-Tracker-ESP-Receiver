# /// script
# requires-python = ">=3.10"
# dependencies = ["pyserial==3.5"]
# ///
"""Forward D1 Mini ESP-NOW samples to the local SlimeVR UDP server."""

import argparse
import binascii
from functools import reduce
from operator import xor
import socket
import struct
import time

import serial


def decode(line):
    if len(line) != 56 or not line.startswith(b"SV"):
        return None
    try:
        frame = binascii.unhexlify(line[2:])
    except ValueError:
        return None
    if reduce(xor, frame) or frame[6] != 0:
        return None
    # dongle-support: MAC, packet ID, tracker/sensor, RSSI, battery, mV, Q15, Q7, XOR.
    values = struct.unpack_from("<7h", frame, 12)
    if not any(values[:4]):
        return None
    return frame[:6], frame[7] & 15, values


class Tracker:
    def __init__(self, mac, server):
        self.mac = mac
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.connect(server)
        self.sock.setblocking(False)
        self.number = 0
        self.last_reply = None
        self.next_handshake = 0
        self.sensors = set()

    def send(self, kind, payload):
        self.number += 1
        self.sock.send(struct.pack(">IQ", kind, self.number) + payload)

    def forward(self, sensor, values):
        now = time.monotonic()
        while True:
            try:
                reply = self.sock.recv(1500)
            except (BlockingIOError, ConnectionResetError, ConnectionRefusedError):
                break
            if reply.startswith(b"\x03Hey OVR =D"):
                print(f"SlimeVR connected: {self.mac.hex(':')}")
                self.sensors.clear()
                self.last_reply = now
            elif self.last_reply is not None:
                self.last_reply = now
                if len(reply) == 16 and reply[:4] == b"\0\0\0\x0a":
                    self.send(10, reply[12:])

        if self.last_reply is None or now - self.last_reply > 3:
            if now >= self.next_handshake:
                self.last_reply = None
                self.next_handshake = now + 1
                name = b"ESP-NOW D1 Mini\0"
                # Six unknown hardware fields, protocol version, firmware name, MAC.
                self.send(3, struct.pack(">24xIB", 22, len(name)) + name + self.mac)
            return
        if sensor not in self.sensors:
            self.send(15, bytes((sensor, 1, 0)))
            self.sensors.add(sensor)
        # SlimeVR packet 23 uses the same fixed-point fields, in network byte order.
        self.send(23, struct.pack(">B7h", sensor, *values))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default="COM5")
    parser.add_argument("--pair", action="store_true", help="enable pairing for 60 seconds")
    args = parser.parse_args()
    trackers = {}
    with serial.Serial(baudrate=921600, timeout=0.02) as receiver:
        receiver.dtr = receiver.rts = False
        receiver.port = args.port
        receiver.open()
        print(f"{args.port} -> SlimeVR 127.0.0.1:6969 (Ctrl+C to stop)")
        time.sleep(0.8)  # Some CH340 drivers pulse reset on open.
        receiver.write(b"p?" if args.pair else b"?")
        pending = b""
        while True:
            chunk = receiver.read(receiver.in_waiting or 1)
            if not chunk:
                continue
            *lines, pending = (pending + chunk).split(b"\n")
            if len(pending) > 256:
                pending = b""
            for line in lines:
                if line.startswith(b"# "):
                    print(line.decode("ascii", "replace").strip())
                    continue
                sample = decode(line)
                if sample is None:
                    continue
                mac, sensor, values = sample
                if mac not in trackers:
                    print(f"Receiving {mac.hex(':')}; waiting for SlimeVR approval")
                    trackers[mac] = Tracker(mac, ("127.0.0.1", 6969))
                try:
                    trackers[mac].forward(sensor, values)
                except (ConnectionResetError, ConnectionRefusedError):
                    # The local server may be stopped or restarting.
                    trackers[mac].last_reply = None


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
    except serial.SerialException as error:
        raise SystemExit(f"Serial error: {error}") from error
