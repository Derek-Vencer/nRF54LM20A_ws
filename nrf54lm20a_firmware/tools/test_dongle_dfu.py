"""Host protocol unit tests, no real USB hardware. Run with Python 3.11."""
import hashlib
import pathlib
import struct
import tempfile
import threading
import unittest
from dongle_dfu import DongleDFU,TARGET,parse_package

class Fake:
    def __init__(self):self.ops=[];self.written=0
    def write(self,q):
        assert len(q)==33 and q[:5]==b"\0DDQ1"
        self.q=q;self.ops.append(q[5]);return len(q)
    def read(self,n,timeout):
        op=self.q[5]
        if op==3:self.written+=self.q[10]
        return b"DDR1"+bytes([op,0,1,1])+struct.pack("<iIIIII",0,0x10700,512*1024,self.written,TARGET,0x10701)

class Tests(unittest.TestCase):
    def test_stage(self):
        image=b"\x3d\xb8\xf3\x96"+bytes(35)
        m=struct.pack("<4sIIII32s",b"DDF1",TARGET,len(image),0x10701,0x10701,hashlib.sha256(image).digest())
        with tempfile.TemporaryDirectory() as d:
            f=pathlib.Path(d)/"t.ddfu";f.write_bytes(m+bytes(64)+image)
            self.assertEqual(parse_package(f)[2],0x10701)
            dev=Fake()
            self.assertEqual(DongleDFU(dev).stage(f,lambda _:None,threading.Event()),0x10701)
            self.assertEqual(dev.ops,[0]+[1]*6+[2]+[3]*3+[4,5,7])
            self.assertEqual(dev.written,len(image))
            f.write_bytes(b"KDF1"+f.read_bytes()[4:])
            with self.assertRaises(ValueError):parse_package(f)
    def test_bad_reply(self):
        dev=Fake();dev.read=lambda *_:b""
        with self.assertRaises(RuntimeError):DongleDFU(dev).command(0)

if __name__=="__main__":unittest.main()
