import unittest
import struct
from rf_dongle_page import query_dongle

class Fake:
    def __init__(self, entries, response):
        self.entries, self.response = entries, response
        self.closed=False
    def enumerate(self, vid, pid):
        assert (vid,pid)==(0x195d,0x9001)
        return self.entries
    def device(self):return self
    def open_path(self,path):assert path==b'dongle'
    def write(self,request):
        self.request=request
        return len(request)
    def read(self,n,ms):return list(self.response)
    def close(self):self.closed=True

D=dict(vendor_id=0x195d,product_id=0x9001,usage_page=0xff61,usage=0x71,path=b'dongle')
K=dict(D,product_id=0x9000,path=b'keyboard')
R=b'RFS1'+struct.pack('<BBHbBHIIIII',19,40,2440,0,2,0,0,12,0,0,0xffffffff)

class TestDongle(unittest.TestCase):
    def test_separate_pid(self):
        fake=Fake([K,D],R)
        self.assertEqual(query_dongle(1,fake)['rx'],12)
        self.assertEqual(fake.request,b'\x00RFQ1\x01'+bytes(27))
        self.assertTrue(fake.closed)
    def test_duplicate(self):
        with self.assertRaises(RuntimeError):query_dongle(0,Fake([D,D],R))
    def test_keyboard_only(self):
        with self.assertRaises(RuntimeError):query_dongle(0,Fake([K],R))
    def test_invalid_response(self):
        fake=Fake([D],b'')
        with self.assertRaises(ValueError):query_dongle(0,fake)
        self.assertTrue(fake.closed)
    def test_report_id(self):
        self.assertEqual(query_dongle(0,Fake([D],b'\0'+R))['frequency_mhz'],2440)

if __name__=='__main__':unittest.main()
