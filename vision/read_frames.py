#!/usr/bin/env python3
"""One explicit Mosaico question, local pipe only. stdout = (u32be size, JPEG)*."""
import argparse
import io
import os
import re
import resource
import secrets
import signal
import socket
import stat
import struct
import sys
import time
from contextlib import contextmanager
from uuid import UUID

SIDE, PAGE = 224, 1024
TOTAL = 12 + SIDE * SIDE + 16
JOIN, STATUS, READ, NEXT, STOP = range(0x70, 0x75)
IFACE = 4


def local_sink(fd):
    mode = os.fstat(fd).st_mode
    if stat.S_ISFIFO(mode):
        return True
    if stat.S_ISSOCK(mode):  # Node/Bun child_process uses a Unix socketpair.
        with socket.socket(fileno=os.dup(fd)) as s:
            return s.family == socket.AF_UNIX and not s.getpeername()
    return False


@contextmanager
def open_interface(serial):
    import usb.core
    import usb.util
    import libusb_package
    devices = libusb_package.find(find_all=True, idVendor=0x303a, idProduct=0x4002)
    found = [d for d in devices if (d.serial_number or '').lower() == serial]
    if len(found) != 1:
        raise ValueError('USB identity unavailable or ambiguous')
    d = found[0]
    # Never reset, detach kernel drivers, set_configuration, probe CDC, or open a camera.
    cfg = d.get_active_configuration()
    itf = cfg[(IFACE, 0)]
    if ((itf.bInterfaceClass,itf.bInterfaceSubClass,itf.bInterfaceProtocol,itf.bNumEndpoints)
            != (255,0x4f,1,0) or usb.util.get_string(d,itf.iInterface) != 'OMP private luma v1'):
        raise ValueError('Wrong interface')
    try:
        usb.util.claim_interface(d, IFACE)
    except usb.core.USBError as e:
        usb.util.dispose_resources(d)
        if e.backend_error_code != -6:  # LIBUSB_ERROR_BUSY only
            raise
        yield None
        return
    try:
        yield d
    finally:
        usb.util.release_interface(d, IFACE)
        usb.util.dispose_resources(d)


def stream(d, question, session, emit):
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM
    from PIL import Image
    key = secrets.token_bytes(16)  # Never on argv, stdout, RPC or disk.
    cmd = question.encode('ascii') + session + key
    aes = AESGCM(key)

    def send(op):
        if d.ctrl_transfer(0x41, op, 0, IFACE, cmd, timeout=300) != len(cmd):
            raise ValueError('Short USB OUT')

    def get(op, value, length):
        data = d.ctrl_transfer(0xc1, op, value, IFACE, length, timeout=300)
        if len(data) != length:
            raise ValueError('Short USB IN')
        return bytes(data)

    joined = False
    try:
        while True:
            send(0x75 if joined else JOIN)  # Renew never binds after a revoke.
            state = get(STATUS,0,1)[0]
            if state == 0:
                return not joined  # Release interface so other queued UUIDs can probe.
            if state not in (1,2):
                raise ValueError('Bad camera state')
            joined = True
            if state == 1:
                time.sleep(.03)
                continue
            frame = bytearray()
            for offset in range(0, TOTAL, PAGE):
                frame.extend(get(READ,offset//PAGE,min(PAGE,TOTAL-offset)))
            pixels = aes.decrypt(bytes(frame[:12]), bytes(frame[12:]), None)
            with Image.frombytes('L', (SIDE,SIDE), pixels) as im, io.BytesIO() as buf:
                im.save(buf, format='JPEG', quality=85)
                jpeg = buf.getvalue()
            if not 1 <= len(jpeg) <= (1<<20) or get(STATUS,0,1) != b'\x02':
                return
            emit(struct.pack('>I',len(jpeg)) + jpeg)
            time.sleep(.20)
            send(NEXT)
    finally:
        send(STOP)  # SIGKILL/USB loss instead expires the device lease.


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--serial', required=True)
    p.add_argument('--question', required=True)
    p.add_argument('--session', default=None)
    args = p.parse_args()
    if (sys.platform != 'darwin' or not local_sink(1) or not re.fullmatch('[0-9a-fA-F]{12}', args.serial)
            or str(UUID(args.question)) != args.question or args.session is not None and not re.fullmatch('[0-9a-f]{32}', args.session)):
        raise ValueError('Require macOS, exact serial/UUID and local stdout pipe')
    resource.setrlimit(resource.RLIMIT_CORE, (0,0))
    def end(*_):
        raise KeyboardInterrupt
    signal.signal(signal.SIGTERM,end)
    signal.signal(signal.SIGHUP,end)
    session = bytes.fromhex(args.session) if args.session else secrets.token_bytes(16)
    def emit(record):
        out = memoryview(record)
        while out:
            out = out[os.write(1,out):]
    parent = os.getppid()
    while parent != 1 and os.getppid() == parent:
        with open_interface(args.serial.lower()) as device:
            if device is not None and not stream(device, args.question, session, emit):
                return
        time.sleep(.25)

if __name__ == '__main__':
    try:
        main()
    except (KeyboardInterrupt,BrokenPipeError):
        pass
    except Exception:
        sys.exit('Private camera session unavailable or ended.')
