#!/usr/bin/env python3
"""Validate tracked PCB-derived mapping and generate C table."""
import argparse
import hashlib
import json
from pathlib import Path

MASKS=((0xfff,0xfff,0xfff,0xfff,0xfed,0xcbd),
       (0xfff,0xfef,0xfdf,0xff7,0x5f7,0x5ff),
       (0x03f,0x03f,0x035,0x03f,0x03f,0x00f))
EXPECTED=[(c,g,w) for c,rows in enumerate(MASKS) for g,m in enumerate(rows,1)
          for w in range(1,13) if m & (1 << (w-1))]
EXCLUDED={(2,3,2),(2,3,4)}

def require(ok,msg):
    if not ok:
        raise ValueError(msg)

def integer(v,lo,hi):
    return type(v) is int and lo<=v<=hi

def key(p):
    return p["chip"],p["group"],p["sw"]

def trigger(p):
    r,s=p["matrix_r"],p["matrix_s"]
    return integer(r,0,16) and integer(s,0,7) and not (r==16 and s<4)

def load(path):
    raw=path.read_bytes()
    data=json.loads(raw)
    require(data["metadata"]["revision"]=="RGB-PHYSICAL-MAP-US-V1.0-review","unexpected map revision")
    positions=data["positions"]
    require(len(positions)==162 and [key(p) for p in positions]==EXPECTED,"active channel set/order mismatch")
    require(len(data["excluded"])==2 and {key(p) for p in data["excluded"]}==EXCLUDED and
            all(p["status"]=="EXCLUDED" for p in data["excluded"]),"excluded channels mismatch")
    refs=set();coords=set();keys=set();rows=[];proposed=0
    for n,p in enumerate(positions):
        c,g,w=key(p)
        require(all(type(v) is int for v in (c,g,w,p["id"])) and p["id"]==n and p["status"]=="ACTIVE","bad ID/status")
        require(p["driver"]==("U10","U11","U16")[c] and p["i2c_addr"]==("0x60","0x63","0x6F")[c],"driver/address mismatch")
        require((p["cs_b"],p["cs_g"],p["cs_r"])==(3*g-2,3*g-1,3*g),"BGR mapping mismatch")
        x,y=p["x"],p["y"]
        require(integer(x,0,4095) and integer(y,0,1318) and (x,y) not in coords,"invalid/duplicate coordinate")
        require(isinstance(p["refdes"],str) and p["refdes"] and p["refdes"] not in refs,"invalid/duplicate refdes")
        coords.add((x,y));refs.add(p["refdes"])
        r=s=255;valid=0
        if p["type"]=="KEY":
            require(p["binding"]=="APP_PHYSICAL_MATRIX" and trigger(p),"bad physical KEY trigger")
            r,s=p["matrix_r"],p["matrix_s"]
            require((r,s) not in keys,"duplicate KEY trigger")
            keys.add((r,s));valid=1
        elif p["type"] in ("ENCODER","CONTROL"):
            require(p["binding"]=="PROPOSED_CONTROL_TRIGGER" and trigger(p),"bad proposed control trigger")
            proposed+=1 # never enabled by default
        else:
            require(p["type"] in ("SIDE","LOGO") and p["binding"]=="" and p["matrix_r"]==p["matrix_s"]=="","unexpected binding")
        rows.append((c,g,w,x,y,r,s,valid))
    require(len(keys)==110 and proposed==30,"trigger count mismatch")
    return rows,hashlib.sha256(raw).hexdigest()

def fixture():
    # Synthetic host-test geometry; never use for target firmware.
    rows=[]
    for n,(c,g,w) in enumerate(EXPECTED):
        r,s=(n%16,n//16) if n<110 else (255,255)
        rows.append((c,g,w,(n%27)*150,(n//27)*240,r,s,int(n<110)))
    return rows,"host-fixture"

def write(rows,identity,out):
    lines=["/* Generated from JSON; do not hand-edit. */",f'#define RGB_PHYSICAL_MAP_ID "{identity[:16]}"',
           "const struct rgb_physical_position rgb_physical_map[FX_CHIPS][FX_GROUPS][FX_SWITCHES] = {"]
    for c,g,w,x,y,r,s,t in rows:
        lines.append(f"    [{c}][{g-1}][{w-1}] = {{{x},{y},{r},{s},1,{t}}},")
    lines.append("};")
    out.write_text("\n".join(lines)+"\n",encoding="ascii")
    print(f"[RGB_MAP] positions={len(rows)} default_triggers={sum(p[-1] for p in rows)} sha256={identity}")

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source",help="reviewed JSON path, or --fixture for host tests")
    parser.add_argument("output",type=Path)
    # --fixture is deliberately parsed as an option rather than a filename.
    parser.add_argument("--fixture",action="store_true")
    a=parser.parse_args()
    if a.fixture and a.source!="-":parser.error("fixture requires '-' as source")
    try:
        rows,identity=fixture() if a.fixture else load(Path(a.source))
        write(rows,identity,a.output)
    except (OSError,ValueError,KeyError,TypeError,IndexError) as e:
        parser.exit(1,f"[RGB_MAP] FAIL: {e}\n")
if __name__=="__main__":main()
