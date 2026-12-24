"""Host-only tests: fast BLE framing, fallback, batch and occupied slot parsing."""
import asyncio
import runpy
from pathlib import Path
from ble_config_transport_v042 import BleConfigTransport
class Fake(BleConfigTransport):
    def __init__(self, mtu, frames):
        self.seq=0;self.fast_enabled=True;self.fast_char=object()
        self.fast_queue=asyncio.Queue();self.mtu=mtu;self.frames=list(frames);self.writes=[]
    def fast_mtu(self):return self.mtu
    async def _write(self,p,characteristic=None):
        self.writes.append((p,characteristic))
        if characteristic is self.fast_char and p[1] in (1,3):
            for f in self.frames:self.fast_queue.put_nowait(f)
    async def _read(self,characteristic=None):return self.frames.pop(0)
async def main():
    data=bytes(range(32))
    f=Fake(69,[bytes((1,1,2,0))+data])
    assert await f._rpc(0x71,(1,0,1,0),True)==data
    assert len(f.writes)==1 and len(f.writes[0][0])==34
    f=Fake(23,[bytes((1,1,0,0))+data[:16],bytes((1,1,1,0))+data[16:]])
    assert await f._rpc(0x71,(1,0,1,0),True)==data
    assert [len(x[0]) for x in f.writes]==[18,18]
    f=Fake(69,[bytes((1,2,0,0))+bytes(16)])
    assert await f._rpc(0x60,(2,),False) is None
    assert len(f.writes)==2 and all(x[1] is None for x in f.writes)
    f=Fake(69,[bytes((2,1,2,0))+data])
    try:await f._rpc(0x71,(1,0,1,0),True)
    except RuntimeError:pass
    else:raise AssertionError("stale reply accepted")
    assert len(f.writes)==1
    f=Fake(69,[])
    try:await f._rpc(0xd2,(),True)
    except RuntimeError:pass
    else:raise AssertionError("BLE DFU accepted")
    assert not f.writes
    print("[BLE_FAST_SELFTEST] PASS full/fragment notification, stale sequence, write fallback, DFU rejection")
def batch_test():
    m=runpy.run_path(str(Path(__file__).with_name("nRF54LM20A_Keyboard_Test_v0.1.42.py")))
    Client=m["Client"]
    class Mock(Client):
        def __init__(self):self.batch_supported=True;self.bitmap_supported=True;self.calls=[];self.emit=lambda *a:None
        def positions(self):return [(r,s) for r in range(16) for s in range(8)]
        def rpc(self,cmd,args=(),**kw):
            self.calls.append((cmd,args))
            if cmd==0x71:
                p,l,n,*coords=args;tag=0
                for c in coords:tag=(tag*31+c)&65535
                return (b"KB\x01"+bytes((p,l,n))+tag.to_bytes(2,"little")+b"".join(c.to_bytes(2,"big") for c in coords)).ljust(32,b"\0")
            assert cmd==0x72
            return (b"SB\x01"+bytes((args[0],0,1))+bytes(16)).ljust(32,b"\0")
        def mt_info(self):return {"count":0,"ready":True}
        def tg_info(self):return {"count":0,"ready":True}
    c=Mock()
    data=c.read_map(1,0)
    assert len(data)==128 and len(c.calls)==11 and all(data[(1,0,r,s)]==r*8+s for r,s in c.positions())
    assert len(c.mt_read_all())==128 and len(c.tg_read_all())==128
    assert len(c.calls)==15
    c.bitmap_supported=False;assert len(c.mt_read_all())==128 and len(c.tg_read_all())==128
    print("[BATCH_APP_SELFTEST] PASS 128 entries in 11 RPCs, empty slot bitmap, legacy empty INFO")
if __name__=="__main__":
    # All mock awaits complete synchronously; no Windows socket/COM loop needed.
    try:main().send(None)
    except StopIteration:pass
    else:raise AssertionError("Unexpected mock coroutine suspension")
    batch_test()