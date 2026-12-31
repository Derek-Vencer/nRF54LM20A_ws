"""USB Dongle-only DDF1 host protocol; never opens keyboard VID/PID."""
import hashlib
import pathlib
import struct
import time
TARGET=0x444c4d32
LIMIT=512*1024

def parse_package(path):
    data=pathlib.Path(path).read_bytes()
    if len(data)<148 or len(data)>LIMIT+116:
        raise ValueError("Invalid Dongle package length")
    magic,target,size,version,build,digest=struct.unpack_from("<4sIIII32s",data)
    image=data[116:]
    if magic!=b"DDF1" or target!=TARGET or size!=len(image) or version!=build or not 0x00010700<=version<=0x000107ff:
        raise ValueError("Not a v0.1.7 Dongle package; keyboard KDF and HEX are not supported")
    if hashlib.sha256(image).digest()!=digest or image[:4]!=b"\x3d\xb8\xf3\x96":
        raise ValueError("Invalid package hash/image header")
    return data[:116],image,version

def version_text(v):
    return ".".join(str(x) for x in v.to_bytes(4,"big"))

class DongleDFU:
    def __init__(self,dev):
        self.dev=dev
    def command(self,op,payload=b"",timeout=5000):
        if not 0<=op<=8 or len(payload)>27:raise ValueError("Invalid DFU command")
        q=b"\0DDQ1"+bytes([op])+payload+bytes(27-len(payload))
        if self.dev.write(q)!=33:raise RuntimeError("Incomplete Dongle HID write")
        raw=bytes(self.dev.read(33,timeout))
        if len(raw)==33 and raw[0]==0:raw=raw[1:]
        if len(raw)!=32 or raw[:5]!=b"DDR1"+bytes([op]):
            raise RuntimeError("Missing/mismatched Dongle DFU reply. Do not retry an uncertain flash command.")
        rc,version,capacity,written,target,release=struct.unpack_from("<iIIIII",raw,8)
        if target!=TARGET:raise RuntimeError("Wrong DFU target")
        if rc:raise RuntimeError(f"Dongle DFU op={op} rc={rc}")
        return dict(state=raw[5],confirmed=bool(raw[6]),swap=raw[7],version=version,
                    capacity=capacity,written=written,release=release)
    def stage(self,path,progress,cancel):
        manifest,image,target=parse_package(path)
        info=self.command(0)
        if not info["confirmed"] or info["state"]!=0 or target<=info["version"] or len(image)>info["capacity"]:
            raise RuntimeError("Dongle not ready, image too large or version not newer")
        def check():
            if cancel.is_set():raise RuntimeError("Cancelled before activation")
        # No automatic retry of mutating operations. Abort is best effort only.
        marked=False
        try:
            for off in range(0,len(manifest),22):
                check();block=manifest[off:off+22];self.command(1,struct.pack("<IB",off,len(block))+block)
            check();progress("Erasing inactive slot...");self.command(2,timeout=90000)
            for off in range(0,len(image),16):
                check();block=image[off:off+16]
                r=self.command(3,struct.pack("<IB",off,len(block))+block)
                if r["written"]!=off+len(block):raise RuntimeError("Dongle byte count mismatch")
                if off%1024==0:progress(f"USB DFU: {off+len(block):,}/{len(image):,} bytes")
            check();progress("Verifying image in inactive slot...");self.command(4,timeout=90000)
            check();marked=True;self.command(5)
            progress("Trial image marked. Rebooting Dongle...")
            self.command(7)
            return target
        except Exception:
            if not marked:
                try:self.command(6)
                except Exception:pass
            raise
