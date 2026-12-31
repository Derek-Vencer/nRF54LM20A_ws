import unittest
import struct
from rf_dongle_page_v048 import query_dongle, run_rf_test

D = dict(vendor_id=0x195d, product_id=0x9001, usage_page=0xff61, usage=0x71, path=b'dongle')
K = dict(D, product_id=0x9000, path=b'keyboard')
def frame(active):
    return b'RFS1' + struct.pack('<BBHbBHIIIII', 19 if active else 17,
                                 40,2440,0,2,0,0,12,0,0,0xffffffff)

class Fake:
    def __init__(self, replies, entries=None):
        self.replies = iter(replies)
        self.entries = [D,K] if entries is None else entries
        self.commands = []
        self.opens = self.closes = 0
    def enumerate(self, vid, pid):
        assert (vid,pid) == (0x195d,0x9001)
        return self.entries
    def device(self): return self
    def open_path(self,path):
        assert path == b'dongle'
        self.opens += 1
    def write(self,request):
        assert request[:5] == b'\x00RFQ1' and request[6:] == bytes(27)
        self.commands.append(request[5])
        return len(request)
    def read(self,n,ms): return next(self.replies)
    def close(self): self.closes += 1

class Clock:
    def __init__(self, cancel_after=None):
        self.t = 0.0
        self.cancel_after = cancel_after
    def now(self): return self.t
    def is_set(self):
        return self.cancel_after is not None and self.t >= self.cancel_after
    def wait(self, seconds):
        self.t += seconds
        return self.is_set()

class TestRF(unittest.TestCase):
    def run_session(self, fake, clock, window=30):
        updates = []
        result = run_rf_test(clock, lambda s,t: updates.append((s,t)), fake,
                             window=window, monotonic=clock.now)
        return result, updates
    def test_single_handle_and_early_inactive(self):
        f = Fake([frame(True),frame(True),frame(False)])
        result, updates = self.run_session(f, Clock())
        self.assertEqual(f.commands,[1,0,0])
        self.assertEqual((f.opens,f.closes),(1,1))
        self.assertFalse(updates[-1][0]['active'])
        self.assertIn('before', result)
    def test_manual_stop(self):
        f = Fake([frame(True),frame(False)])
        result, updates = self.run_session(f, Clock(cancel_after=0.5))
        self.assertEqual(f.commands,[1,2])
        self.assertEqual((f.opens,f.closes),(1,1))
        self.assertFalse(updates[-1][0]['active'])
    def test_host_boundary(self):
        f = Fake([frame(True),frame(True),frame(True),frame(False)])
        result, updates = self.run_session(f, Clock(), window=0.5)
        self.assertEqual(f.commands,[1,0,0,2])
        self.assertIn('Inactive',result)
    def test_start_timeout_attempts_stop(self):
        f = Fake([b'',frame(False)])
        with self.assertRaises(ValueError):
            self.run_session(f, Clock())
        self.assertEqual(f.commands,[1,2])
        self.assertEqual((f.opens,f.closes),(1,1))
    def test_strict_device_identity(self):
        f = Fake([],entries=[K])
        with self.assertRaises(RuntimeError): query_dongle(0,f)
        self.assertEqual(f.opens,0)
    def test_single_refresh_report_id(self):
        f = Fake([b'\0'+frame(False)])
        self.assertEqual(query_dongle(0,f)['rx'],12)
        self.assertEqual((f.opens,f.closes),(1,1))
if __name__ == '__main__':
    unittest.main()
