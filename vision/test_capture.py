"""Synthetic USB transport only: never enumerate hardware or open a camera."""
import io
import os
import socket
import struct
import tempfile
import unittest
from unittest.mock import patch
from cryptography.exceptions import InvalidTag
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from PIL import Image
import read_frames as reader

UUID = '9f1fcfaf-0d25-460b-8e4d-24abe7c72b90'

class Interface:
    def __init__(self, states, corrupt=False):
        self.states = iter(states)
        self.corrupt = corrupt
        self.pages = 0
        self.stopped = False

    def ctrl_transfer(self, direction, op, page, iface, data, timeout):
        if direction == 0x41:
            if data[:36].decode() != UUID or iface != 4:
                raise ValueError('wrong session')
            if op == reader.JOIN:
                nonce = bytes(12)
                pixels = bytes([90])*(reader.SIDE**2)
                self.frame = nonce + AESGCM(data[-16:]).encrypt(nonce,pixels,None)
                if self.corrupt:
                    self.frame = self.frame[:-1] + bytes([self.frame[-1]^1])
            self.stopped |= op == reader.STOP
            return len(data)
        if op == reader.STATUS:
            return bytes([next(self.states)])
        self.pages += 1
        return self.frame[page*reader.PAGE:page*reader.PAGE+data]

class ReaderTests(unittest.TestCase):
    def run_stream(self, d):
        out = []
        with patch.object(reader.time, 'sleep'):
            reader.stream(d, UUID, bytes(16), out.append)
        return out

    def test_verified_jpeg_and_revoke(self):
        d = Interface([1,2,2,0]); frame, = self.run_stream(d)
        self.assertEqual(struct.unpack('>I',frame[:4])[0],len(frame)-4)
        with Image.open(io.BytesIO(frame[4:])) as im:
            self.assertEqual((im.format, im.size, im.getpixel((30,30))), ('JPEG',(224,224),90))
        self.assertTrue(d.stopped)

    def test_no_consent_and_revocation_during_read(self):
        d = Interface([0]); self.assertEqual(self.run_stream(d),[]); self.assertEqual(d.pages,0)
        d = Interface([2,0]); self.assertEqual(self.run_stream(d),[]); self.assertTrue(d.stopped)

    def test_corrupt_or_foreign_session_never_emits(self):
        d = Interface([2],True)
        with self.assertRaises(InvalidTag):
            self.run_stream(d)
        self.assertTrue(d.stopped)

    def test_no_file_or_public_socket_sink(self):
        with tempfile.TemporaryFile() as f, socket.socket() as tcp:
            self.assertFalse(reader.local_sink(f.fileno())); self.assertFalse(reader.local_sink(tcp.fileno()))
        a,b = os.pipe()
        try:
            self.assertTrue(reader.local_sink(b))
        finally:
            os.close(a); os.close(b)
        a,b = socket.socketpair()
        with a,b:
            self.assertTrue(reader.local_sink(b.fileno()))

if __name__ == '__main__':
    unittest.main()
