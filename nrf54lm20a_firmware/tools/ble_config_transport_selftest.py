"""Host-only regression: BLE framing, reply/no-reply, rejection and test events.
Does not claim Windows WinRT or target GATT interoperability."""
import asyncio
from ble_config_transport import BleConfigTransport

class Fake(BleConfigTransport):
    def __init__(self, frames):
        self.seq=0
        self.frames=list(frames)
        self.writes=[]
        self.event_char=object()
    async def _write(self,p):
        self.writes.append(p)
    async def _read(self, characteristic=None):
        return self.frames.pop(0)

async def main():
    data=bytes(range(32))
    f=Fake([bytes((1,0,0,0))+bytes(16),
            bytes((1,1,0,0))+data[:16],
            bytes((1,1,1,0))+data[16:]])
    assert await f._rpc(1,(),True)==data
    assert f.writes==[bytes((1,0,0xFA,1))+bytes(14),bytes((1,1))+bytes(16),bytes((1,2))]
    f=Fake([bytes((1,2,0,0))+bytes(16)])
    assert await f._rpc(0x60,(2,),False) is None
    assert len(f.writes)==2
    f=Fake([bytes((1,3,0,0))+(-16).to_bytes(4,'little',signed=True)+bytes(12)])
    try:await f._rpc(3,(78,86,1),True)
    except RuntimeError as e:assert 'rc=-16' in str(e)
    else:raise AssertionError("rejected reset accepted")
    assert len(f.writes)==2
    f=Fake([bytes((2,1,0,0))+bytes(16)])
    try:await f._rpc(1,(),True)
    except RuntimeError:pass
    else:raise AssertionError("stale sequence accepted")
    assert len(f.writes)==2
    f=Fake([])
    try:await f._rpc(0xD2,(),True)
    except RuntimeError:pass
    else:raise AssertionError("BLE DFU accepted")
    assert not f.writes
    f=Fake([bytes((2,0,0,0,1,4,3,1,2,0,1,0))+bytes(8)])
    packets=await f._events(2)
    assert len(packets)==2 and b"[MATRIX_RAW] PRESS R4 S3" in packets[0] and b"ENC1 DIR=CW" in packets[1]
    print("[BLE_CONFIG_APP_SELFTEST] PASS fragmentation, status, stale sequence, no retry, USB-only DFU, physical events")

if __name__=='__main__':asyncio.run(main())