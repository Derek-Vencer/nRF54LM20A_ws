"""Fake-HID regression tests, no actual radio."""
import struct
import unittest
from rf_dongle_page_v049 import KEYBOARD,DONGLE,RFSession,settings,compare,synchronized_test

def ptx(state=0,sent=0,ok=0,fail=0,noack=0):
    return b'PTS2'+struct.pack('<4B4I2i',state,1|(2*noack),40,2,sent,ok,fail,4*sent,0,0)
def prx(active,rx=0):
    return b'RDS2'+struct.pack('<4B4I',2+int(active),40,2,0,rx,0,0,0)+bytes(8)
def bits(tag,page,seqs):
    arr=bytearray(125)
    for i in seqs:arr[i//8]|=1<<(i%8)
    return tag+bytes([page,5,0])+arr[25*page:25*(page+1)]
class FakeDevice:
    def __init__(self,owner):self.owner=owner;self.identity=None
    def open_path(self,path):self.identity=path;self.owner.opens.append(path)
    def write(self,q):
        self.owner.commands.append((self.identity,q[5],q[6:10]))
        assert len(q)==33
        return len(q)
    def read(self,*_):
        return self.owner.replies[self.identity].pop(0)
    def close(self):self.owner.closes.append(self.identity)
class FakeHID:
    def __init__(self,k,d):self.replies={KEYBOARD:k,DONGLE:d};self.commands=[];self.opens=[];self.closes=[]
    def enumerate(self,*_):
        return [dict(zip(('vendor_id','product_id','usage_page','usage'),x),path=x) for x in (KEYBOARD,DONGLE)]
    def device(self):return FakeDevice(self)
class Clock:
    def __init__(self):self.t=0
    def now(self):return self.t
    def is_set(self):return False
    def wait(self,s):self.t+=s;return False
class TestRF(unittest.TestCase):
    def test_settings(self):
        self.assertEqual(settings(40,2,0,-4),b'\x28\x02\x00\xfc')
        with self.assertRaises(ValueError):settings(81,2,0,0)
    def test_bitmap_comparison(self):
        self.assertEqual(compare({'sent':4,'ok':2},{'rx':3},{0,1},{0,2,3}),
                         dict(rx_only=2,tx_only=1,neither=0,both=1))
    def test_sequence_guard(self):
        with self.assertRaises(RuntimeError):compare({'sent':3,'ok':1},{'rx':1},{3},{1})
    def test_paired_order_and_bitmap(self):
        k=[ptx(),ptx(1),ptx(3,1000,2,998),b'PTD2'+struct.pack('<IIi',0,0,0)+bytes(16)]
        k += [bits(b'PBM2',i,{0,1}) for i in range(5)]
        d=[b'RDS2'+struct.pack('<4B4I',0,255,0,0,0,0,0,0)+bytes(8),prx(True),prx(True,3),prx(False,3)]
        d += [bits(b'RBM2',i,{0,2,3}) for i in range(5)]
        f=FakeHID(k,d);c=Clock();updates=[]
        result=synchronized_test(c,lambda *x:updates.append(x),settings(40,2,0,0),hid_module=f,clock=c.now)
        self.assertIn('Complete',result)
        self.assertEqual([(x[0],x[1]) for x in f.commands[:5]],[(KEYBOARD,0),(DONGLE,0),(DONGLE,1),(KEYBOARD,1),(KEYBOARD,0)])
        self.assertEqual(updates[-1][3]['rx_only'],2)
        self.assertEqual(len(f.opens),2);self.assertEqual(len(f.closes),2)
    def test_start_reply_lost_stops_prx(self):
        f=FakeHID([ptx(),b'',ptx(4)],[prx(False),prx(True),prx(False)])
        c=Clock()
        with self.assertRaises(RuntimeError):synchronized_test(c,lambda *x:None,settings(40,2,0,0),hid_module=f,clock=c.now)
        self.assertIn((KEYBOARD,2,b'\0'*4),f.commands)
        self.assertIn((DONGLE,2,b'\0'*4),f.commands)
if __name__=='__main__':unittest.main()
