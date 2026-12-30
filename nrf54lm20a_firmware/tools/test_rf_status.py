import struct
import unittest
from rf_status import decode_rf_status, channel_text

def pkt(flags=31,ch=40,mhz=2440,rssi=-55,phy=2,res=0,tx=123,rx=120,ack=118,retry=5,age=9):
    return b"RFS1"+struct.pack("<BBHbBHIIIII",flags,ch,mhz,rssi,phy,res,tx,rx,ack,retry,age)

class RFStatusTests(unittest.TestCase):
    def test_real_fields(self):
        s=decode_rf_status(pkt())
        self.assertEqual(s["channel"],40)
        self.assertEqual(s["frequency_mhz"],2440)
        self.assertEqual(s["rssi_dbm"],-55)
        self.assertIn("2440 MHz",channel_text(s))
    def test_unknown_fields(self):
        s=decode_rf_status(pkt(0,255,0,0,0,0,0,0,0,0,0xffffffff))
        self.assertIsNone(s["channel"])
        self.assertIsNone(s["frequency_mhz"])
        self.assertIsNone(s["rssi_dbm"])
        self.assertIn("Frequency --",channel_text(s))
    def test_reject_invalid(self):
        for d in (pkt(mhz=2441),pkt(ch=81,mhz=2481),pkt(ch=1,mhz=2401),
                  pkt(flags=0x80),pkt(flags=2),pkt(res=1),pkt(rssi=1),pkt(age=0xffffffff),
                  pkt(flags=15),pkt()[:-1],b"NOPE"+pkt()[4:]):
            with self.subTest(d=d):
                with self.assertRaises(ValueError):decode_rf_status(d)
    def test_configured_not_active(self):
        s=decode_rf_status(pkt(1,2,2402,0,2,0,0,0,0,0,0xffffffff))
        self.assertIn("radio inactive",channel_text(s))
        self.assertFalse(s["authenticated"])
    def test_channel_bounds(self):
        for ch in (2,40,80):
            self.assertEqual(decode_rf_status(pkt(ch=ch,mhz=2400+ch))["frequency_mhz"],2400+ch)
if __name__ == "__main__":unittest.main()
