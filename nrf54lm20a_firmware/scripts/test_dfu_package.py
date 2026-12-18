#!/usr/bin/env python3
"""Package structure regression tests, no target or signing key needed."""
import struct
import dfu_package as d

V = "0.2.5.14"

def image(flags=0x100, load=0x10000, signature=b"signature-a"):
    return (struct.pack("<IIHHIIBBHI",0x96f3b83d,load,32,0,8,flags,0,2,5,14)
            + b"\0"*4 + b"payload!" + struct.pack("<HH",0x6907,4+len(signature)) + signature)

def confirmed(raw,align=16):
    tail=d.confirmed_tail(align)
    return raw + b"\xff"*(d.PRIMARY_SIZE-len(raw)-len(tail)) + tail

def reject(fn):
    try:
        fn()
    except ValueError:
        return
    raise AssertionError("Invalid image accepted")

def main():
    img=image()
    assert d.image_header(img,V)==32
    assert d.image_header(image(0,0),V)==32
    for flags in (1,4,8,16,32,0x104,0x200,0x400,0x800,0x80000000):
        reject(lambda: d.image_header(image(flags),V))
    reject(lambda: d.image_header(image(0x100,0x102000),V))
    reject(lambda: d.image_header(image(0,0x10000),V))
    reject(lambda: d.image_header(img,"0.2.5.15"))
    # A different signature TLV and length must not invalidate an otherwise
    # identical signed payload; real signatures are checked by imgtool.
    for align in (8,16,32):
        cb=confirmed(image(signature=b"other-signature"),align)
        assert d.validate_images(img,cb,V,align)>0
        reject(lambda: d.validate_images(img,cb[:-1]+b"\0",V,align))
        reject(lambda: d.validate_images(img,cb[:-1],V,align))
        reject(lambda: d.validate_images(img+b"\xff"*32,cb,V,align))
        reject(lambda: d.validate_images(img,cb[:33]+b"X"+cb[34:],V,align))
        reject(lambda: d.validate_images(img,cb[:200]+b"\0"+cb[201:],V,align))
    reject(lambda: d.validate_images(img,confirmed(img,8),V,16))
    reject(lambda: d.validate_images(img[:-1],confirmed(img),V,16))
    print("[DFU_PACKAGE_SELFTEST] PASS: ROM_FIXED primary only, payload match, TLV bounds, confirm trailer and padding")

if __name__ == "__main__":
    main()
