#!/usr/bin/env python3
"""nRF54LM20A Keyboard Test v0.1.49 - wired and wireless diagnostic bench tool, Python 3.11+.
Usage: py nRF54LM20A_Keyboard_Test_v0.1.49.py [--demo|--selftest]
Uses FF60:0061 API + FF00:0001 debug, not global OS keyboard hooks.
"""
import argparse
import hashlib
import json
import struct
import socket
from pathlib import Path
import dataclasses
import queue
import re
import threading
import time
import tkinter as tk
from tkinter import ttk, messagebox, filedialog
from battery_recorder_v041 import BatteryRecorder, POWER_TELEMETRY_CMD, decode_power_report, selftest as battery_recorder_selftest

from rf_dongle_page_v049 import RFDonglePage

VERSION = 'v0.1.49'
CONNECT_TARGETS = ('Auto', 'JP_WIRE', 'JP_WIRELESS')
WIRELESS_DIAGNOSTIC_PRODUCT = 'nRF54LM20A Wireless GPIO Debug'
VID, PID = 0x195D, 0x9000
API_PAGE, API_USAGE = 0xFF60, 0x0061
DBG_PAGE, DBG_USAGE = 0xFF00, 1
PHYSICAL_MASK = (0x0FFFF, 0x0FFFF, 0x0FFFF, 0x0EFFF, 0x06FFD, 0x1FF97, 0x1FFFF, 0x1FFFF)
ROTARY = {(16,0):'ENC1 CW', (16,1):'ENC1 CCW', (16,2):'ENC2 CW', (16,3):'ENC2 CCW'}
AUTO = 255
ACTIONS = {0:'Disabled', 0xFFFF:'Transparent', 0x2001:'Fn (hold Layer 1)', 0x2002:'Fn_1 (hold Layer 2)', 0x3000:'Profile Cycle 1-2-3',
           0x3001:'Switch to Profile 1', 0x3002:'Switch to Profile 2', 0x3003:'Switch to Profile 3',
           0x10B5:'Next track', 0x10B6:'Previous track', 0x10CD:'Play / Pause', 0x10E2:'Speaker mute',
           0x10E9:'Volume Up', 0x10EA:'Volume Down',
           0x106F:'Screen Brightness Up', 0x1070:'Screen Brightness Down'}
ACTIONS.update({4+i:chr(65+i) for i in range(26)})
ACTIONS.update({0x1E+i:c for i,c in enumerate('1234567890')})
ACTIONS.update({0x28:'Enter',0x29:'Esc',0x2A:'Backspace',0x2B:'Tab',0x2C:'Space',0x2D:'-',0x2E:'=',0x2F:'[',0x30:']',0x31:'\\',0x32:'Non-US #',0x33:';',0x34:"'",0x35:'`',0x36:',',0x37:'.',0x38:'/',0x39:'Caps Lock',0x46:'Print Screen',0x47:'Scroll Lock',0x48:'Pause',0x49:'Insert',0x4A:'Home',0x4B:'Page Up',0x4C:'Delete',0x4D:'End',0x4E:'Page Down',0x4F:'Right',0x50:'Left',0x51:'Down',0x52:'Up',0x53:'Num Lock',0x54:'Num /',0x55:'Num *',0x56:'Num -',0x57:'Num +',0x58:'Num Enter',0x62:'Num 0',0x63:'Num .',0x65:'Menu',0xE0:'Left Ctrl',0xE1:'Left Shift',0xE2:'Left Alt',0xE3:'Left Win',0xE4:'Right Ctrl',0xE5:'Right Shift',0xE6:'Right Alt',0xE7:'Right Win'})
ACTIONS.update({0x3A+i:f'F{i+1}' for i in range(12)})
ACTIONS.update({0x68+i:f'F{i+13}' for i in range(12)})
ACTIONS.update({0x59+i:f'Num {i+1}' for i in range(9)})
ACTIONS.update({0x4000+i:f'Local {i:02X} (diagnostic)' for i in range(1,19)})
ACTIONS[0x4013]='NKRO Toggle (Global)'
WIRELESS_CHANNEL_ACTIONS=tuple(range(0x4014,0x4019))
ACTIONS.update(dict(zip(WIRELESS_CHANNEL_ACTIONS,('BT1','BT2','BT3','BT4','RF (Reserved)'))))
BASE_MEDIA_ORDER = (0x10E9, 0x10EA, 0x10E2, 0x10CD, 0x10B6, 0x10B5, 0x106F, 0x1070)
EXTENDED_MEDIA = {
    0x10B7: 'Stop Track',
    0x10B3: 'Fast Forward',
    0x10B4: 'Rewind',
    0x10CC: 'Eject / Stop-Eject',
    0x1183: 'Launch Media Player',
    0x118A: 'Launch Email',
    0x1192: 'Calculator',
    0x1194: 'File Explorer / My Computer',
    0x1221: 'Browser Search',
    0x1223: 'Browser Home',
    0x1224: 'Browser Back',
    0x1225: 'Browser Forward',
    0x1226: 'Browser Stop',
    0x1227: 'Browser Refresh',
    0x122A: 'Browser Favorites',
    0x119F: 'Control Panel',
    0x11CB: 'Launch Assistant',
    0x129F: 'Mission Control (macOS)',
    0x12A0: 'Launchpad (macOS)',
    0x1196: 'Launch Internet Browser',
}
ACTIONS.update(EXTENDED_MEDIA)
MEDIA_ORDER = BASE_MEDIA_ORDER + tuple(EXTENDED_MEDIA)
BRIGHTNESS = {0x106F, 0x1070}
MEDIA = set(MEDIA_ORDER)
DIRECT_PROFILES = (0x3001, 0x3002, 0x3003)
CONTROL_ORDER = DIRECT_PROFILES + (0x3000, 0x2001, 0x2002)
MACRO_ACTIONS = tuple(0x5001+i for i in range(10))
ACTIONS.update({v:f'Macro {i+1}' for i,v in enumerate(MACRO_ACTIONS)})
MACRO_COUNT, MACRO_STEPS = 10, 180
MACRO_EMPTY = (0,0,0,0) # delay type, ms, action, keycode
MACRO_TYPES=('FIXED','RANDOM')
MACRO_EVENTS=('NONE','PRESS','RELEASE')

def macro_valid(step):
    if len(step)!=4:return False
    t,d,a,k=step
    return t in (0,1) and 0<=d<=65535 and a in (0,1,2) and (k==0 if a==0 else 4<=k<=0xE7 or k in MEDIA)

def macro_bytes(step):
    if not macro_valid(step):raise ValueError('Invalid Macro step. Use keyboard or Consumer codes; NONE needs 0000.')
    t,d,a,k=step
    return bytes((t,d&255,d>>8,a,k&255,k>>8))

def macro_decode(b):
    if len(b)!=6:raise ProtocolError('Invalid Macro step length')
    step=(b[0],b[1]|b[2]<<8,b[3],b[4]|b[5]<<8)
    if not macro_valid(step):raise ProtocolError('Invalid Macro step data')
    return step

def macro_parse(text):
    result=[]
    for no,line in enumerate(text.splitlines(),1):
        line=line.split('#',1)[0].strip()
        if not line:continue
        try:
            t,d,a,k=line.upper().split()
            step=(MACRO_TYPES.index(t),int(d,10),MACRO_EVENTS.index(a),int(k,16))
            if not macro_valid(step):raise ValueError('invalid delay/action/keycode')
            result.append(step)
        except (ValueError,IndexError) as e:raise ValueError(f'Line {no}: {e}. Expected FIXED/RANDOM ms PRESS/RELEASE/NONE HEX') from e
    if len(result)>MACRO_STEPS:raise ValueError('Maximum 180 steps')
    return result

def macro_text(steps):
    return '\n'.join(f'{MACRO_TYPES[t]} {d} {MACRO_EVENTS[a]} 0x{k:04X}' for t,d,a,k in steps)



def action_choices(layer, rotary=False, brightness=False, consumer_full=False, profile_direct=False, macro=False, nkro=False, wireless_channels=False):
    # Physical controls and media first; rotary still lists media first.
    order = CONTROL_ORDER + MACRO_ACTIONS + MEDIA_ORDER + tuple(v for v in sorted(ACTIONS) if v not in MEDIA and v not in CONTROL_ORDER and v not in MACRO_ACTIONS)
    return [f'{v:04X}  {ACTIONS[v]}' for v in order if valid_action(v,layer,rotary,brightness,consumer_full,profile_direct,macro,nkro,wireless_channels)]


def valid_action(a, layer, rotary=False, brightness=False, consumer_full=False, profile_direct=False, macro=False, nkro=False, wireless_channels=False):
    if a in WIRELESS_CHANNEL_ACTIONS:return wireless_channels and not rotary
    if a==0x4013:return nkro and not rotary
    if a in MACRO_ACTIONS: return macro and not rotary
    if a in DIRECT_PROFILES: return profile_direct and not rotary
    if a in EXTENDED_MEDIA and not consumer_full: return False
    if a in BRIGHTNESS and not brightness: return False
    basic = a == 0 or 4 <= a <= 0xE7 or a in MEDIA or (a == 0xFFFF and layer > 0)
    return basic or (not rotary and (a in (0x2001,0x2002,0x3000) or 0x4001 <= a <= 0x40FF))


def action_name(a):
    if a is None: return 'Not read'
    return ACTIONS.get(a, f'Local {a & 255:02X}' if 0x4001<=a<=0x40FF else f'Usage 0x{a:04X}')


# Visual-editor helpers; all values are the existing native firmware codes.
MACRO_KEY_CODES = tuple(dict.fromkeys((*range(4,0xE8),*MEDIA_ORDER)))
MACRO_KEY_CHOICES = tuple(f'{k:04X}  {action_name(k)}' for k in MACRO_KEY_CODES if k in ACTIONS)
MACRO_KEY_NAMES = {action_name(k).casefold():k for k in MACRO_KEY_CODES if k in ACTIONS}
MACRO_KEY_NAMES.update({'ctrl':0xE0,'control':0xE0,'shift':0xE1,'alt':0xE2,'win':0xE3,
                        'windows':0xE3,'cmd':0xE3,'super':0xE3,'escape':0x29,
                        'return':0x28,'spacebar':0x2C,'del':0x4C,'backspace':0x2A,
                        'mute':0x10E2,'volup':0x10E9,'voldown':0x10EA})

def macro_key_value(value):
    text=value.strip()
    # Explicit hex (0x or four digits) takes priority; a single digit or
    # letter means the key with that printed name, not a raw usage number.
    match=re.fullmatch(r'(?:0[xX]([0-9a-fA-F]{1,4})|([0-9a-fA-F]{4}))',text)
    named=re.fullmatch(r'([0-9a-fA-F]{4})\s+(.+)',text)
    if match:k=int(match.group(1) or match.group(2),16)
    elif named and named.group(2).casefold()==action_name(int(named.group(1),16)).casefold():k=int(named.group(1),16)
    elif text.casefold() in MACRO_KEY_NAMES:k=MACRO_KEY_NAMES[text.casefold()]
    else:raise ValueError(f'Unknown key: {text!r}. Use a key name or 4-digit hex (e.g. A, 0004, 10E9).')
    if not macro_valid((0,0,1,k)):raise ValueError(f'0x{k:04X} is not a supported Macro key.')
    return k

def macro_chord(value):
    # Match the whole name first (e.g. Num +); otherwise split a chord.
    try:return [macro_key_value(value)]
    except ValueError:pass
    tokens=value.split('+')
    if len(tokens)<2 or any(not x.strip() for x in tokens):raise ValueError('Enter a key or a combination such as Ctrl+C or 00E0+0006.')
    keys=[macro_key_value(t) for t in tokens]
    if len(keys)!=len(set(keys)):raise ValueError('A combination cannot contain duplicate keys.')
    if any(k in MEDIA for k in keys):raise ValueError('Consumer keys can be tapped alone, not combined with other keys.')
    return keys

def macro_tap_steps(value,delay_type,before,hold):
    keys=macro_chord(value)
    if delay_type not in (0,1) or not 0<=before<=65535 or not 0<=hold<=65535:raise ValueError('Delay and hold must be 0..65535 ms.')
    # Press in entered order, release in reverse order. Each step's delay
    # is BEFORE that event, matching firmware; subsequent events use 0 ms.
    return [(delay_type if i==0 else 0,before if i==0 else 0,1,k) for i,k in enumerate(keys)] + [(0,hold if i==0 else 0,2,k) for i,k in enumerate(reversed(keys))]


@dataclasses.dataclass(frozen=True)
class Tile:
    r: int
    s: int
    label: str
    x: float
    y: float
    w: float = 1
    h: float = 1
    default: int = 0
    rotary: bool = False
    @property
    def pos(self): return self.r, self.s


def layout():
    # Physical positions from the current private US matrix map. The graphical
    # placement is a bench layout, not a mechanical drawing.
    out=[]
    def t(r,s,label,x,y,w=1,h=1,a=0,rot=False): out.append(Tile(r,s,label,x,y,w,h,a,rot))
    def row(s,y,start,items):
        x=start
        for r,label,w,a in items:
            t(r,s,label,x,y,w,a=a); x+=w
    # Dedicated top control area. CW/CCW are virtual rotation slots; push is physical.
    top=[(16,1,'E1 CCW',0,0,1.45,True,0),(0,7,'E1 Push',1.45,0,1.45,False,0x4007),(16,0,'E1 CW',2.9,0,1.45,True,0),
         (7,7,'Profile',4.6,0,1.45,False,0x3000),(8,7,'Rate',6.05,0,1.45,False,0x4009),(9,7,'Mic mute',7.5,0,1.45,False,0x400A),
         (10,7,'Haptic',8.95,0,1.45,False,0x400B),(11,7,'Prev',10.65,0,1.45,False,0x10B6),(12,7,'Play/Pause',12.1,0,1.45,False,0x10CD),
         (13,7,'Next',13.55,0,1.45,False,0x10B5),(14,7,'Quick 1',15.25,0,1.45,False,0x400C),(15,7,'Quick 2P',16.7,0,1.45,False,0x400D),
         (16,7,'Quick 2',18.15,0,1.45,False,0x400E),(16,6,'AI-PM',19.6,0,1.45,False,0x4010),
         (16,3,'E2 CCW',21.6,0,1.45,True,0),(15,6,'E2 Push',23.05,0,1.45,False,0x4008),(16,2,'E2 CW',24.5,0,1.45,True,0),
         (16,5,'Access menu',21.3,1.05,3.2,False,0x4012)]
    # Fit all 17 top-row controls into the original 24.5-unit canvas.
    # Preserve their group gaps and the right edge; do not move Access menu
    # or change any physical coordinate, default keycode or protocol.
    top_scale=24.5/25.95
    for r,s,label,x,y,w,rot,a in top:
        if y==0: x,w=x*top_scale,w*top_scale
        t(r,s,label,x,y,w,a=a,rot=rot)
    # Function row and six macro keys (left column).
    ys=[2.35,3.65,4.65,5.65,6.65,7.65]
    for i,y in enumerate(ys): t(i+1,7,f'M{6-i}',0,y,1.15,a=0x4006-i)
    t(0,0,'Esc',1.55,ys[0],a=0x29)
    for i in range(12): t(i+1,0,f'F{i+1}',3.05+i+0.35*(i//4),ys[0],a=0x3A+i)
    for i,(lab,a) in enumerate([('PrtSc',0x46),('ScrLk',0x47),('Pause',0x48)]): t(13+i,0,lab,17.0+i,ys[0],a=a)
    row(1,ys[1],1.55,[(0,'` ~',1,0x35)]+[(i+1,c,1,0x1E+i) for i,c in enumerate('1234567890')]+[(11,'- _',1,0x2D),(12,'= +',1,0x2E),(13,'Backspace',2,0x2A)])
    row(2,ys[2],1.55,[(0,'Tab',1.5,0x2B)]+[(i+1,c,1,ord(c)-61) for i,c in enumerate('QWERTYUIOP')]+[(11,'[ {',1,0x2F),(12,'] }',1,0x30),(13,'\\ |',1.5,0x31)])
    row(3,ys[3],1.55,[(0,'Caps',1.75,0x39)]+[(i+1,c,1,ord(c)-61) for i,c in enumerate('ASDFGHJKL')]+[(10,'; :',1,0x33),(11,"' \"",1,0x34),(13,'Enter',2.25,0x28)])
    row(4,ys[4],1.55,[(0,'L Shift',2.25,0xE1)]+[(i+2,c,1,ord(c)-61) for i,c in enumerate('ZXCVBNM')]+[(9,', <',1,0x36),(10,'. >',1,0x37),(11,'/ ?',1,0x38),(13,'R Shift',2.75,0xE5)])
    row(5,ys[5],1.55,[(0,'L Ctrl',1.25,0xE0),(1,'L Win',1.25,0xE3),(2,'L Alt',1.25,0xE2),(4,'Space',6.25,0x2C),(7,'R Alt',1.25,0xE6),(8,'Fn',1.25,0x2001),(9,'Menu',1.25,0x65),(10,'R Ctrl',1.25,0xE4)])
    for s,y,labels,base in [(1,ys[1],['Ins','Home'],0x49),(2,ys[2],['Del','End'],0x4C)]:
        for i,lab in enumerate(labels): t(14+i,s,lab,17.0+i,y,a=base+i)
    # Actual navigation coordinates: S1 R13 is Backspace, R14/15 Ins/Home;
    # PgUp is S3 R14; PgDn is S3 R15. S2 R14/15 Del/End.
    # The schematic routes the third navigation column into S3.
    t(14,3,'PgUp',19,ys[1],a=0x4B);t(15,3,'PgDn',19,ys[2],a=0x4E)
    t(14,4,'Up',18,ys[4],a=0x52)
    for i,(r,lab,a) in enumerate([(11,'Left',0x50),(12,'Down',0x51),(13,'Right',0x4F)]): t(r,5,lab,17+i,ys[5],a=a)
    for i,(r,lab,a) in enumerate([(14,'Num',0x53),(15,'/',0x54)]): t(r,5,lab,20.5+i,ys[1],a=a)
    t(0,6,'*',22.5,ys[1],a=0x55); t(1,6,'-',23.5,ys[1],a=0x56)
    for i in range(3): t(2+i,6,str(7+i),20.5+i,ys[2],a=0x5F+i)
    t(5,6,'+',23.5,ys[2],h=2,a=0x57)
    for i in range(3): t(6+i,6,str(4+i),20.5+i,ys[3],a=0x5C+i)
    for i in range(3): t(9+i,6,str(1+i),20.5+i,ys[4],a=0x59+i)
    t(12,6,'Enter',23.5,ys[4],h=2,a=0x58);t(13,6,'0',20.5,ys[5],w=2,a=0x62);t(14,6,'.',22.5,ys[5],a=0x63)
    assert len(out)==128 and len({k.pos for k in out})==128, (len(out),len({k.pos for k in out}))
    assert {k.pos for k in out if not k.rotary} == {(r,s) for s,m in enumerate(PHYSICAL_MASK) for r in range(17) if m&(1<<r)}
    return out


TILES=layout()
BY_POS={k.pos:k for k in TILES}
PHYSICAL=tuple(k.pos for k in TILES if not k.rotary)
ROT_POS=tuple(ROTARY)
SOCD_COUNT = 120
SOCD_EMPTY = (0,0,0,0,0,0,0,0,4)
SOCD_MODES = ('0  Last Input Priority', '1  Primary Priority (A)',
              '2  Secondary Priority (B)', '3  Neutral', '4  Disable')
SOCD_KEY_LABELS = {pos: f'{BY_POS[pos].label}   [R{pos[0]} S{pos[1]}]' for pos in PHYSICAL}
SOCD_LABEL_POS = {label:pos for pos,label in SOCD_KEY_LABELS.items()}
DEMO_FACTORY = {(16,0):0x1070,(16,1):0x106F,(16,2):0x10EA,(16,3):0x10E9,(9,5):0x2002}


def valid_socd(cfg, populated=True):
    if len(cfg)!=9 or cfg[8] not in range(5): return False
    if tuple(cfg)==SOCD_EMPTY: return True
    for p,l,r,col in (cfg[:4],cfg[4:8]):
        if p not in (1,2,3) or l not in (0,1,2) or not 0<=r<17 or not 0<=col<8 or (r,col) in ROTARY: return False
        if populated and (r,col) not in SOCD_KEY_LABELS: return False
    return tuple(cfg[2:4])!=tuple(cfg[6:8])


def socd_overlap(a,b):
    return a[8]!=4 and b[8]!=4 and any(tuple(x)==tuple(y) for x in (a[:4],a[4:8]) for y in (b[:4],b[4:8]))


def socd_reply(d,cmd,group):
    if len(d)!=32 or d[1]!=cmd or d[2]!=group: raise ProtocolError('SOCD reply mismatch; reconnect and read actual settings.')
    if d[0]:
        reason={1:'Invalid group, key, layer or mode',2:'A key/context is already assigned to another enabled SOCD group',3:'Keyboard busy; release every key and retry'}.get(d[0],f'Device status {d[0]}')
        raise ProtocolError('SOCD: '+reason)
    if cmd==0xB2:
        cfg=tuple(d[3:12]); flags=d[12]
        if not valid_socd(cfg,False) or flags&~15 or ((flags>>2)&~(flags&3)): raise ProtocolError('Invalid SOCD configuration/status reply')
        return cfg,flags


MT_COUNT=128
MT_EMPTY=bytes(11)
MT_RELEASE=0x00020511
MT_KEY_CHOICES=tuple(f'{k:04X}  {action_name(k)}' for k in sorted(ACTIONS) if 4<=k<=0xE7)

def mt_key_value(value):
    k=macro_key_value(value)
    if not 4<=k<=0xE7:raise ValueError('Mod Tap requires a single Keyboard HID usage (0004-00E7).')
    return k

def mt_fields(cfg, populated=True):
    if len(cfg)!=11:raise ValueError('Invalid Mod Tap entry length')
    if cfg==MT_EMPTY:return None
    p,l,r,s=cfg[:4];hold=int.from_bytes(cfg[4:6],'big');click=int.from_bytes(cfg[6:8],'big');term=int.from_bytes(cfg[8:10],'little');interrupt=cfg[10]
    if (p not in (1,2,3) or l not in (0,1,2) or not 0<=r<17 or not 0<=s<8 or (r,s) in ROTARY
        or (populated and (r,s) not in PHYSICAL) or not 4<=hold<=0xE7 or not 4<=click<=0xE7 or not 10<=term<=5000 or interrupt not in (0,1)):
        raise ValueError('Invalid Mod Tap coordinate, keyboard usage or 10-5000 ms tapping term.')
    return p,l,r,s,hold,click,term,interrupt

def mt_entry(p,l,r,s,hold,click,term,interrupt):
    cfg=bytes((p,l,r,s))+hold.to_bytes(2,'big')+click.to_bytes(2,'big')+term.to_bytes(2,'little')+bytes((interrupt,))
    mt_fields(cfg);return cfg

def mt_reply(d,cmd,slot):
    if len(d)!=32 or d[:5]!=b'MT\x01'+bytes((cmd,slot)):
        raise ProtocolError('Mod Tap reply mismatch; reconnect and read device settings.')
    if d[5]:raise ProtocolError('Mod Tap: '+{1:'Invalid entry',2:'Duplicate key or SOCD overlap',3:'Busy: release all keys and stop playback',4:'Storage not ready / save verification failed'}.get(d[5],f'status {d[5]}'))
    if cmd==0xC3:
        if d[6]!=MT_COUNT or d[7]>MT_COUNT or d[8] not in (0,1):raise ProtocolError('Invalid Mod Tap status')
        return dict(count=d[7],ready=bool(d[8]),pending=d[9],clicks=int.from_bytes(d[10:14],'little'),holds=int.from_bytes(d[14:18],'little'),late=int.from_bytes(d[18:22],'little'),skips=int.from_bytes(d[22:26],'little'))
    cfg=d[6:17]
    try:mt_fields(cfg,False)
    except ValueError as e:raise ProtocolError(str(e)) from e
    return cfg

TG_COUNT=128
TG_EMPTY=bytes(6)
TG_RELEASE=0x00020512

def tg_fields(cfg):
    if len(cfg)!=6:raise ValueError('Invalid Toggle Key entry length')
    if cfg==TG_EMPTY:return None
    p,l,r,s=cfg[:4];key=int.from_bytes(cfg[4:6],'big')
    if p not in (1,2,3) or l not in (0,1,2) or (r,s) not in PHYSICAL or not 4<=key<=0xE7:
        raise ValueError('Toggle Key requires a populated physical switch and keyboard usage 0004-00E7.')
    return p,l,r,s,key

def tg_entry(p,l,r,s,key):
    cfg=bytes((p,l,r,s))+key.to_bytes(2,'big');tg_fields(cfg);return cfg

def tg_key_value(value):
    k=macro_key_value(value)
    if not 4<=k<=0xE7:raise ValueError('Toggle Key requires one Keyboard HID usage (0004-00E7).')
    return k

def tg_reply(d,cmd,slot):
    if len(d)!=32 or d[:5]!=b'TG\x01'+bytes((cmd,slot)):
        raise ProtocolError('Toggle Key reply mismatch; reconnect and read device settings.')
    if d[5]:raise ProtocolError('Toggle Key: '+{1:'Invalid entry',2:'Duplicate key or Mod Tap / SOCD overlap',3:'Busy: release all physical keys and stop playback',4:'Storage not ready / save verification failed'}.get(d[5],f'status {d[5]}'))
    if cmd==0xC7:
        if d[6]!=TG_COUNT or d[7]>TG_COUNT or d[8] not in (0,1) or d[9]>d[7]:raise ProtocolError('Invalid Toggle status')
        return dict(count=d[7],ready=bool(d[8]),active=d[9],on=int.from_bytes(d[10:14],'little'),off=int.from_bytes(d[14:18],'little'))
    cfg=d[6:12]
    try:tg_fields(cfg)
    except ValueError as e:raise ProtocolError(str(e)) from e
    if d[12] not in (0,1) or (d[12] and cfg==TG_EMPTY):raise ProtocolError('Invalid Toggle latch state')
    return cfg,bool(d[12])

RGB_RELEASE=0x00020513
RGB_STAGE2_RELEASE=0x00020514
RGB_FIX_RELEASE=0x00020515
FX_RELEASE=0x00020516
PHYSICAL_FX_RELEASE=0x00020517
RGB_BOOST_RELEASE=0x00020518
RGB_PERSIST_RELEASE=0x00020519
RGB_POWER_RELEASE=0x0002051A
RGB_DUAL_RELEASE=0x0002051B
RGB_INDEPENDENT_RELEASE=0x0002051C
RGB_PROFILE_RELEASE=0x0002051D
RGB_RESUME_RELEASE=0x0002051E
NKRO_RELEASE=0x0002051F
NKRO_CMD=0x6C
NKRO_TOGGLE=0x4013
PROFILE_RGB_JOBS={"fx_set","fx_pixel","fx_bind","fx_power","fx_keypress","fx_lighting","rgb_off"}
KEYPRESS_SPEEDS=("0.5×","0.75×","1.0×","1.5×","2.0×")
KEYPRESS_MODES=("Reactive","Ripple")
KEYPRESS_DEFAULT=(1,1,2,255,255,255)
RGB_LOAD_LIMIT=74205
FX_MODES=("OFF", "Static Color", "Breathing", "Color Cycle", "Rainbow Wave", "Reactive", "Ripple", "Custom Per-Key RGB")
FX_STATES=("Idle / off", "Starting", "Running", "Stopping", "Unsafe cleanup")
RGB_MULTI_COUNTS=(1,2,4,8,16)
RGB_STATIC_MAX=100
RGB_MAP_SHA256="52fcafccc6e7c6b296c9dea39049e5ac2bcf823fef35279684982f5d437f7183"
RGB_SCOPES=("All keyboard zones", "U10 Left / Side-L", "U11 Right / Side-R", "U16 Media / Encoder / Logo")
RGB_SCOPE_MASK=(7,1,2,4)
RGB_STATES=('Idle / off','Probing','Resetting','Programming','Lit','Fault / off')
RGB_CHIPS=('U10  CHROMA-216  Left / Side-L','U11  CHROMA-216  Right / Side-R','U16  CHROMA-108  Media / Encoders / Logo')
RGB_ADDRESSES=(0x60,0x63,0x65,0x6F)
RGB_ROWS=(
    (
        ('Side-L1','Side-L7','M6','Esc',*tuple(f'F{i}' for i in range(1,9))),
        ('Side-L2','Side-L8','M5','` ~',*tuple('12345678')),
        ('Side-L3','Side-L9','M4','Tab',*tuple('QWERTYUI')),
        ('Side-L4','Side-L10','M3','Caps',*tuple('ASDFGHJK')),
        ('Side-L5',None,'M2','L Shift',None,*tuple('ZXCVBNM')),
        ('Side-L6',None,'M1','L Ctrl','L Win','L Alt',None,'Space',None,None,'R Alt','Fn'),
    ),(
        ('F9','F10','F11','F12','PrtSc','ScrLk','Pause','Num /','Num *','Num -','Side-R1','Side-R7'),
        ('9','0','-','=',None,'Backspace','Ins','Home','PgUp','Num Lock','Side-R2','Side-R8'),
        ('O','P','[',']','Backslash',None,'Del','End','PgDn','Num 7','Side-R3','Side-R9'),
        ('L',';','Quote',None,'Enter','Num 4','Num 5','Num 6','Num 8','Num 9','Side-R4','Side-R10'),
        (',','.','/',None,'R Shift','Up','Num 1','Num 2','Num 3',None,'Side-R5',None),
        ('Menu','R Ctrl','Left','Down','Right','Num 0','Num .','Num Enter','Num +',None,'Side-R6',None),
    ),(
        ('ENC1 LED1','ENC1 LED2','ENC1 LED3','ENC1 LED4','Profile LED1','Profile LED2'),
        ('Rate LED1','Rate LED2','Mic mute LED1','Mic mute LED2','Haptic LED1','Haptic LED2'),
        ('Logo1','Logo2 / NC (verify)','Logo3','B: Mic mute / G,R: Logo4','Prev LED1','Prev LED2'),
        ('Play/Pause LED1','Play/Pause LED2','Next LED1','Next LED2','Quick1 LED1','Quick1 LED2'),
        ('ENC2 LED1','ENC2 LED2','ENC2 LED3','ENC2 LED4','Quick2P LED1','Quick2P LED2'),
        ('Quick2 LED1','Quick2 LED2','AI-PM LED1','AI-PM LED2',None,None),
    ),
)
RGB_MAPS=tuple({f'{name}   |   SW{sw} / CS{3*g-2}-{3*g}':(sw,g) for g,row in enumerate(rows,1) for sw,name in enumerate(row,1) if name is not None} for rows in RGB_ROWS)
assert all(len(row)==(6 if c==2 else 12) for c,rows in enumerate(RGB_ROWS) for row in rows)

# The firmware's population mask uses the same positions. The two ambiguous
# U16 triplets remain individually selectable but are not used automatically.
RGB_SCAN=tuple((chip,sw,g,label) for chip,m in enumerate(RGB_MAPS) for label,(sw,g) in m.items()
               if (chip,sw,g) not in ((2,2,3),(2,4,3)))
def rgb_scope_count(scope):
    return sum(bool(scope&(1<<chip)) for chip,sw,g,label in RGB_SCAN) if 1<=scope<=7 else 0

def rgb_static_args(scope,color,pct,cap=RGB_STATIC_MAX):
    if not 1<=scope<=7 or len(color)!=3 or any(not 0<=v<=255 for v in color) or not 1<=pct<=cap:
        raise ValueError(f'Select a valid zone, RGB values 0..255 and brightness 1..{cap}%.')
    if not any((v*pct+50)//100 for v in color):raise ValueError('Effective PWM is zero. Use All Off or increase brightness.')
    return (scope,*color,pct)

def rgb_static_load(scope,color,pct):
    weighted=sum(n for bit,n in ((1,66),(2,64),(4,64)) if scope&bit)
    return weighted*sum((v*pct+50)//100 for v in color)

def rgb_multi_args(chip,count,color):
    if chip not in (0,1,2) or count not in RGB_MULTI_COUNTS or len(color)!=3 or any(not 0<=v<=255 for v in color) or not any(color):
        raise ValueError('Select one driver, 1/2/4/8/16 positions, nonzero raw PWM 0..255.')
    return (chip,count,*color)

FX_PIXELS={f'{RGB_CHIPS[c].split()[0]}  {label}':(c,sw,g) for c,sw,g,label in RGB_SCAN}
FX_PIXEL_SET=set(FX_PIXELS.values())

def fx_args(mode,scope,pct,color,period,fast,fps,cap=RGB_STATIC_MAX):
    if mode not in range(0,8) or not 1<=scope<=7 or not 0<=pct<=cap or len(color)!=3 or any(not 0<=v<=255 for v in color) or not 250<=period<=10000 or fast not in (0,1) or not 1<=fps<=30:
        raise ValueError(f'Effect: zone 1..7, brightness 0..{cap}%, RGB 0..255, period 250..10000 ms, FPS 1..30.')
    return (mode,scope,pct,*color,period&255,period>>8,fast,fps)

def fx_pixel_args(pixel,color):
    if tuple(pixel) not in FX_PIXEL_SET or len(color)!=3 or any(not 0<=v<=255 for v in color):raise ValueError('Select a populated RGB position and valid color.')
    return (*pixel,*color)

def fx_bind_args(pixel,pos,xy):
    if tuple(pixel) not in FX_PIXEL_SET:raise ValueError('Select a populated RGB position.')
    if tuple(pos)==(255,255):return (*pixel,255,255,0,0)
    if tuple(pos) not in PHYSICAL or len(xy)!=2 or any(not 0<=v<=31 for v in xy):raise ValueError('Select a physical switch and X/Y 0..31.')
    return (*pixel,*pos,*xy)

def fx_decode(d,cmd):
    if len(d)!=32 or d[:4]!=b'FX\x01'+bytes((cmd,)) or d[4]>=len(FX_STATES) or d[5]>=len(FX_MODES) or d[14] not in (0,1) or d[15] not in (25,100):
        raise ProtocolError('Invalid FX01 reply; check firmware v0.2.5.22 or later.')
    state,mode,scope,pct,r,g,b,fps=d[4:12];period=int.from_bytes(d[12:14],'little')
    if pct>d[15] or scope>7 or fps>30 or (mode and (not scope or not fps or not 250<=period<=10000)):
        raise ProtocolError('Invalid RGB effect configuration reply.')
    rc,error,frames,ms,overruns=struct.unpack_from('<iiIHH',d,16)
    return dict(state=state,mode=mode,scope=scope,pct=pct,rgb=(r,g,b),fps=fps,period=period,fast=d[14],cap=d[15],rc=rc,error=error,frames=frames,ms=ms,overruns=overruns)

def power_args(reverse,timeout,pct,down,up,save=False):
    if reverse not in (0,1) or not 0<=timeout<=3600 or not 0<=pct<=100 or not 100<=down<=5000 or not 100<=up<=5000:
        raise ValueError('Standby: timeout 0-3600 s, brightness 0-100%, fades 100-5000 ms.')
    return (reverse,*struct.pack('<HBHH',timeout,pct,down,up),int(bool(save)))
def power_decode(d,cmd):
    if len(d)!=32 or d[:4]!=b'RX\x01'+bytes((cmd,)) or d[4]>1 or d[14]>3 or d[15]>1 or d[26]>1 or d[27]>1:
        raise ProtocolError('Invalid RX01 RGB power reply.')
    timeout,pct,down,up=struct.unpack_from('<HBHH',d,5)
    try:power_args(d[4],timeout,pct,down,up)
    except ValueError as e:raise ProtocolError(str(e)) from e
    effective=int.from_bytes(d[12:14],'little')/256
    if effective>100:raise ProtocolError('Invalid effective brightness.')
    rc,fps,avg,maximum=struct.unpack_from('<iHHH',d,16)
    return dict(reverse=d[4],timeout=timeout,pct=pct,down=down,up=up,effective=effective,state=d[14],fast=d[15],rc=rc,fps=fps/100,avg=avg/10,maximum=maximum,limited=bool(d[26]),saved=bool(d[27]))
def keypress_args(enabled,mode,speed,color):
    a=(int(enabled),int(mode),int(speed),*tuple(color))
    if len(a)!=6 or a[0] not in (0,1) or a[1] not in (1,2) or not 0<=a[2]<5 or any(not 0<=v<=255 for v in a[3:]):
        raise ValueError('Invalid Keypress Light settings')
    return a
def keypress_decode(d):
    if len(d)!=32 or d[:4]!=b'KL\x01\xec' or d[10]!=80 or d[11]>128:raise ProtocolError('Invalid KL01 reply')
    try:a=keypress_args(*d[4:7],d[7:10])
    except ValueError as e:raise ProtocolError(str(e)) from e
    return dict(args=a,active=d[11],drops=int.from_bytes(d[12:16],'little'),rc=struct.unpack_from('<i',d,16)[0])
def lighting_decode(d):
    if len(d)!=32 or d[:4]!=b'RL\x01\xed' or d[4]>1 or d[5]>1 or d[20]>3 or d[21]>3 or d[22]>7 or d[23]>1:raise ProtocolError('Invalid RL01 reply')
    a=tuple(d[6:16]);mode,scope,pct,r,g,b,lo,hi,fast,fps=a
    try:fx_args(mode,scope,pct,(r,g,b),lo|(hi<<8),fast,fps)
    except ValueError as e:raise ProtocolError(str(e)) from e
    return dict(enabled=bool(d[4]),saved=bool(d[5]),args=a,rc=struct.unpack_from('<i',d,16)[0],op=d[20],profile=d[21],saved_mask=d[22],shared_saved=bool(d[23]),revision=int.from_bytes(d[24:28],'little'))
def pixel_decode(d,pixel):
    if len(d)!=32 or d[:4]!=b'PX\x01\xee' or tuple(d[4:7])!=tuple(pixel) or d[10]>2:raise ProtocolError('Invalid PX01 reply')
    return dict(pixel=tuple(pixel),rgb=tuple(d[7:10]),binding=d[10],pos=tuple(d[11:13]),rc=struct.unpack_from('<i',d,16)[0])
def rgb_decode(d,cmd):
    if len(d)!=32 or d[:4]!=b'RG\x01'+bytes((cmd,)) or d[4]>=len(RGB_STATES) or d[5]&~15 or d[6]&~15 or d[7] not in (0,*RGB_ADDRESSES[2:]) or d[14] not in (4,8,16):
        raise ProtocolError('Invalid RGB lab reply')
    state,flags=d[4:6]
    if bool(flags&4)!=(state in (1,2,3)) or bool(flags&8)!=(state==4) or (state==4 and flags&2):
        raise ProtocolError('Inconsistent RGB lab state')
    mode=d[15];count=int.from_bytes(d[28:30],'little')
    if mode not in (0,1,2,3) or d[30] not in (0,25,100) or d[31] not in (0,1):raise ProtocolError('Invalid RGB mode / cap')
    if mode==1:
        if d[8]!=255 or not 1<=d[9]<=7 or not 1<=d[10]<=d[30] or count!=rgb_scope_count(d[9]) or d[30] not in (25,100):
            raise ProtocolError('Invalid static RGB geometry or brightness')
    elif mode==2:
        if not d[31] or d[8]>2 or d[9] not in RGB_MULTI_COUNTS or d[10] or count!=d[9] or d[30] not in (25,100):
            raise ProtocolError('Invalid multi LED geometry')
    elif mode==3:
        if state not in (3,4) or flags&2:raise ProtocolError('Invalid effect ownership state')
    elif state==4 and (d[8]>2 or not 1<=d[9]<=(6 if d[8]==2 else 12) or not 1<=d[10]<=6):
        raise ProtocolError('Invalid lit LED coordinates')
    return dict(state=state,ready=bool(flags&1),dark=bool(flags&2),busy=bool(flags&4),lit=bool(flags&8),ack=d[6],media=d[7],chip=d[8],sw=d[9],group=d[10],rgb=tuple(d[11:14]),gcc=d[14],mode=mode,scope=d[9] if mode==1 else (1<<d[8] if mode==2 else 0),brightness=d[10] if mode==1 else 0,count=count,cap=d[30],multi=bool(d[31]),rc=int.from_bytes(d[16:20],'little',signed=True),error=int.from_bytes(d[20:24],'little',signed=True),remaining=int.from_bytes(d[24:28],'little'))

class ProtocolError(RuntimeError): pass
class TransportError(ProtocolError): pass

DFU_TARGET=0x4C4D3230
DFU_LIMIT=512*1024
DFU_MIN_RELEASE=0x0002050E  # first compatible signed MCUboot release
DFU_FLAG_DOWNGRADE=0x40
DFU_MANIFEST=116
DFU_PRIMARY_START=0x10000
DFU_IMAGE_F_ROM_FIXED=0x100
DFU_STATES=('Idle','Receiving','Verifying','Verified','Marking','Test boot pending','Abort required','Recovery required')

def dfu_release_text(r):
    return '.'.join(str(x) for x in r.to_bytes(4,'big'))

def dfu_display_release(r):
    # Keep signed numeric release comparisons unchanged; 5-part labels do not fit KDF1.
    return '0.2.5.20.1 (signed 0.2.5.21)' if r==RGB_FIX_RELEASE else dfu_release_text(r)


def dfu_package(data):
    if not 116<len(data)<=DFU_LIMIT+116:raise ProtocolError('Invalid KDF file size')
    magic,target,size,release,counter,digest=struct.unpack_from('<4sIIII32s',data)
    image=data[116:]
    if magic!=b'KDF1' or target!=DFU_TARGET or size!=len(image) or not release or counter!=release:
        raise ProtocolError('Invalid KDF target / manifest / length')
    if hashlib.sha256(image).digest()!=digest:raise ProtocolError('KDF SHA-256 mismatch; do not use this file')
    if len(image)<32:raise ProtocolError('Short MCUboot image')
    im,load,hdr,prot,sz,flags,major,minor,rev,build=struct.unpack_from('<IIHHIIBBHI',image)
    if im!=0x96F3B83D or hdr<32 or not sz or hdr+sz+prot+4>len(image):
        raise ProtocolError('Invalid MCUboot image header / payload bounds')
    image_version=(major,minor,rev,build)
    if image_version!=tuple(release.to_bytes(4,'big')):
        raise ProtocolError('MCUboot image version '+'.'.join(map(str,image_version))+' does not match KDF '+dfu_release_text(release))
    # Match the firmware package helper: NCS may set ROM_FIXED for the
    # primary address even in offset-swap mode. Keep a strict allowlist.
    if (flags,load) not in ((0,0),(DFU_IMAGE_F_ROM_FIXED,DFU_PRIMARY_START)):
        raise ProtocolError(f'Unsupported MCUboot flags=0x{flags:08X}, load=0x{load:08X}; expected 0/0 or ROM_FIXED/0x10000')
    body_end=hdr+sz
    if prot and (prot<4 or struct.unpack_from('<HH',image,body_end)!=(0x6908,prot)):
        raise ProtocolError('Invalid MCUboot protected TLV')
    signed_end=body_end+prot
    tlv_magic,tlv_total=struct.unpack_from('<HH',image,signed_end)
    tlv_end=signed_end+tlv_total
    if tlv_magic!=0x6907 or tlv_total<4 or tlv_end>len(image):
        raise ProtocolError('Invalid MCUboot image TLV bounds')
    if len(image)-tlv_end>=16 or any(x!=0xff for x in image[tlv_end:]):
        raise ProtocolError('Unexpected update padding or boot trailer; select an unpadded KDF update image')
    return dict(manifest=data[:116],image=image,size=size,release=release,digest=digest.hex(),flags=flags,load=load)

def dfu_update_error(pkg,d):
    """One eligibility rule for the GUI, upload worker and tests."""
    if not d or not d.get('ready') or d.get('rc'):
        return 'Get device status to check update eligibility.'
    running=d['release']; target=pkg['release']
    if target==running:
        return 'SAME VERSION - select a different signed KDF.'
    if target<DFU_MIN_RELEASE:
        return 'INCOMPATIBLE VERSION - minimum signed DFU version is 0.2.5.14.'
    if target<running and not d.get('downgrade'):
        return 'DOWNGRADE BLOCKED - running FW is upgrade-only. First update to v0.2.5.16 or a compatible bidirectional release.'
    if pkg['size']>d['capacity']:
        return 'PACKAGE TOO LARGE - exceeds device update capacity.'
    if not d.get('confirmed'):
        return 'Confirm or roll back the current trial before another update.'
    if not d.get('storage') or not d.get('idle'):
        return 'Release all keys and Toggle latches, then wait for storage / keyboard idle.'
    if d.get('state')!=0 or d.get('swap')!=1 or d.get('manifest') or d.get('reboot'):
        return 'An update is already in progress; inspect device status.'
    return None

def dfu_package_notice(pkg,d):
    reason=dfu_update_error(pkg,d)
    if reason:return reason
    if pkg['release']<d['release']:
        return 'DOWNGRADE - signed older version eligible. Back up settings; verify trial before confirmation.'
    return 'UPGRADE - signed newer version eligible. Signature authentication occurs on device.'

def dfu_decode(data,cmd):
    if len(data)!=32 or data[:4]!=b'DF\x01'+bytes((cmd,)) or data[8]>=len(DFU_STATES) or data[9]&~127 or data[10]>116:
        raise ProtocolError('Invalid USB DFU status reply')
    written,size,release,capacity,target=struct.unpack_from('<IIIII',data,12)
    if target!=DFU_TARGET or capacity>DFU_LIMIT or written>size or size>DFU_LIMIT:
        raise ProtocolError('Invalid USB DFU geometry')
    return dict(rc=int.from_bytes(data[4:8],'little',signed=True),state=data[8],ready=bool(data[9]&1),confirmed=bool(data[9]&2),trial=bool(data[9]&4),storage=bool(data[9]&8),idle=bool(data[9]&16),reboot=bool(data[9]&32),downgrade=bool(data[9]&DFU_FLAG_DOWNGRADE),manifest=data[10],swap=data[11],written=written,size=size,release=release,capacity=capacity)


def decode_profile(d):
    if len(d)!=32 or d[3:6]!=b'KM\x01' or d[0] not in (1,2,3) or d[1] not in (1,3,5,7) or d[2]!=d[1].bit_length()-1:
        raise ProtocolError('Invalid profile reply: '+d.hex(' '))
    forced=d[9] if d[6:9]==b'LY\x01' else None
    if forced not in (None,0,1,2,255) or (forced not in (None,255) and d[1]!=(1<<(forced+1))-1):
        raise ProtocolError('Invalid forced layer reply')
    return dict(profile=d[0],mask=d[1],layer=d[2],forced=forced,storage=d[10:13]==b'NV\x01',rotary=d[13:16]==b'EN\x01',snapshot=d[16:19]==b'TS\x01',brightness=d[19:22]==b'CC\x01',consumer_full=d[19:22]==b'CC\x01' and d[22:25]==b'CM\x01',profile_direct=d[25:28]==b'PC\x01',socd=d[28:31]==b'SC\x01',macro=d[31]==1 and d[10:13]==b'NV\x01')


def decode_nv(d):
    if len(d)!=32 or d[:3]!=b'NV\x01' or d[3]&~7 or d[4] not in (0,1,2) or d[5] not in (1,2,3) or d[6] not in (0,1,2,3):
        raise ProtocolError('Invalid storage reply: '+d.hex(' '))
    return dict(ready=bool(d[3]&1),dirty=bool(d[3]&2),blocked=bool(d[3]&4),load=d[4],active=d[5],saved=d[6],failures=d[7],writes=int.from_bytes(d[8:12],'little'),error=int.from_bytes(d[12:16],'little',signed=True),result=int.from_bytes(d[16:20],'little',signed=True),modtap=d[20:23]==b'MT\x01',toggle=d[23:26]==b'TG\x01',rgb=d[26:29]==b'RG\x01',rgb_static=d[26:32]==b'RG\x01RS\x01')


def decode_nkro(d):
    if len(d)!=32 or d[:4]!=b'NK\x01\x6c' or any(x>1 for x in d[4:10]):
        raise ProtocolError('Invalid NKRO status reply')
    enabled,pending,target,saved,report,effective=map(bool,d[4:10])
    if effective!=(enabled and report):raise ProtocolError('Inconsistent NKRO protocol status')
    return dict(enabled=enabled,pending=pending,target=target,saved=saved,report=report,effective=effective,rc=struct.unpack_from('<i',d,16)[0])


def decode_snapshot(d):
    if len(d)!=32 or d[:3]!=b'TS\x01' or d[3]&~7: raise ProtocolError('Invalid matrix snapshot')
    masks=[int.from_bytes(d[4+s*3:7+s*3],'little') for s in range(8)]
    if any(x>>17 for x in masks): raise ProtocolError('Invalid matrix mask')
    if not d[3]&1 or d[3]&4: return None
    return {(r,s) for s,m in enumerate(masks) for r in range(17) if m&(1<<r)}


class Decoder:
    def __init__(self): self.expected=None; self.partial=None
    def feed(self,data):
        d=bytes(data)
        if len(d)==65 and d[0]==0: d=d[1:]
        if len(d)!=64: raise ProtocolError('Debug HID packet length')
        if d[:2]!=b'\xA5\x5A':
            b=d.rstrip(b'\x00')
            return [b.decode('utf-8','replace').strip()] if b else []
        version,flags=d[2:4]; seq=int.from_bytes(d[4:6],'little'); n=d[6]
        if version!=1 or flags&~7 or (flags&4 and not flags&2) or not 1<=n<=56 or d[7] or any(d[8+n:]) or (not flags&2 and n!=56):
            self.partial=None; raise ProtocolError('Invalid debug frame')
        lines=[]
        if self.expected is not None and seq!=self.expected:
            lines.append('[HOST] WARN debug sequence gap'); self.partial=None
        self.expected=(seq+1)&0xFFFF
        if flags&1:
            if self.partial is not None: lines.append('[HOST] WARN incomplete debug record')
            self.partial=bytearray()
        if self.partial is None: return lines
        self.partial.extend(d[8:8+n])
        if len(self.partial)>1024: self.partial=None; raise ProtocolError('Oversize debug record')
        if flags&2:
            s=self.partial.decode('utf-8','replace').strip(); self.partial=None
            if flags&4: lines.append('[HOST] WARN truncated debug record')
            lines.extend(s.splitlines())
        return lines


class HidTransport:
    def __init__(self):
        import hid
        devices=hid.enumerate(VID,PID)
        def find(page,usage):
            return [d for d in devices if d.get('usage_page')==page and d.get('usage')==usage]
        apis,dbgs=find(API_PAGE,API_USAGE),find(DBG_PAGE,DBG_USAGE)
        if len(apis)!=1 or len(dbgs)!=1:
            raise TransportError(f'Connect exactly one supported USB keyboard. API collections={len(apis)}, debug collections={len(dbgs)}. Close other test tools.')
        a,b=apis[0],dbgs[0]
        if a.get('serial_number') and b.get('serial_number') and a['serial_number']!=b['serial_number']:
            raise TransportError('API and debug serial numbers differ')
        self.api=hid.device(); self.debug=hid.device()
        try:
            self.api.open_path(a['path']); self.debug.open_path(b['path']); self.debug.set_nonblocking(1)
            self.serial=a.get('serial_number') if a.get('serial_number') and a.get('serial_number')==b.get('serial_number') else None
            self.product=a.get('product_string') or self.api.get_product_string() or ''
            self.diagnostic=self.product.strip().casefold()==WIRELESS_DIAGNOSTIC_PRODUCT.casefold()
        except Exception:
            self.close(); raise
    def close(self):
        for d in (self.api,self.debug):
            try: d.close()
            except Exception: pass
    def rpc(self,cmd,args=(),reply=True,timeout=1800):
        p=bytes((0xFA,cmd,*args))
        if len(p)>32: raise ProtocolError('Request too long')
        try:
            if self.api.write(list(b'\x00'+p.ljust(32,b'\x00')))!=33: raise TransportError('Short HID write')
            if not reply: return None
            d=bytes(self.api.read(64,timeout_ms=timeout))
            if len(d)==33 and d[0]==0: d=d[1:]
            if len(d)!=32: raise TransportError(f'FA {cmd:02X}: timeout or short reply ({len(d)} bytes); reconnect before retrying')
            return d
        except TransportError: raise
        except Exception as e: raise TransportError(str(e)) from e
    def debug_packets(self,limit=32):
        try:
            for _ in range(limit):
                d=self.debug.read(65)
                if not d: break
                yield d
        except Exception as e: raise TransportError('Debug HID disconnected: '+str(e)) from e


class DemoTransport:
    """No hardware access. Provides the same reply formats for UI/selftest."""
    def __init__(self):
        self.p=1; self.forced=AUTO; self.writes=0; self.dirty=False; self.saved=0; self.seq=0
        self.maps={}; self.reset_maps(); self.last_change=0
        self.dfu_release=0x0002050E;self.dfu_old=self.dfu_release;self.dfu_manifest=bytearray();self.dfu_image=bytearray();self.dfu_state=0;self.dfu_size=0;self.dfu_next=0;self.dfu_confirmed=True;self.dfu_swap=1
        self.rgb_state=0;self.rgb_ack=0;self.rgb_media=0;self.rgb_deadline=0;self.rgb_error=0;self.rgb_pixel=(0,0,0,0,0,0);self.rgb_mode=0
        self.fx_cfg=(0,0,0,0,0,0,0,0,0,0);self.fx_deadline=0;self.fx_started=0;self.fx_pixels={};self.fx_bindings={}
    def nkro_reset(self):
        self.nkro_enabled=True;self.nkro_disk=True;self.nkro_target=True;self.nkro_pending=False;self.nkro_rc=0;self.nkro_writes=0
        self.nkro_wait=0;self.nkro_fail=0
    def nkro_rpc(self,a):
        if self.dfu_release<NKRO_RELEASE:raise ProtocolError('Legacy firmware has no NKRO control')
        op=a[0] if a else 255;rc=self.nkro_rc
        if op==1:
            if len(a)!=2 or a[1] not in (0,1):rc=-22
            elif self.dfu_state or not self.dfu_confirmed or getattr(self,'paused',False):rc=-16
            else:
                self.nkro_target=bool(a[1]);self.nkro_pending=self.nkro_enabled!=self.nkro_target;self.nkro_rc=rc=0
        elif op!=0:rc=-22
        elif self.nkro_pending and self.nkro_wait:self.nkro_wait-=1
        elif self.nkro_pending:
            self.nkro_pending=False;self.nkro_rc=rc=self.nkro_fail
            if not rc:self.nkro_enabled=self.nkro_disk=self.nkro_target;self.nkro_writes+=1
        report=getattr(self,'nkro_report',True)
        return (b'NK\x01\x6c'+bytes((self.nkro_enabled,self.nkro_pending,self.nkro_target,True,report,self.nkro_enabled and report))+bytes(6)+struct.pack('<i',rc)).ljust(32,b'\x00')
    def reset_maps(self):
        self.nkro_reset()
        self.maps={(p,l,k.r,k.s): (DEMO_FACTORY.get(k.pos,k.default) if l==0 else 0xFFFF) for p in range(1,4) for l in range(3) for k in TILES}
        self.groups=[SOCD_EMPTY for _ in range(SOCD_COUNT)]
        self.macros=[[] for _ in range(MACRO_COUNT)];self.macro_stage=None;self.mt_slots=[MT_EMPTY]*MT_COUNT;self.tg_slots=[TG_EMPTY]*TG_COUNT;self.tg_active=set();self.tg_on=self.tg_off=0
    def change(self): self.dirty=True; self.last_change=time.monotonic()
    def close(self): pass
    def debug_packets(self,limit=32): return iter(())
    def nv(self):
        if self.dirty and time.monotonic()-self.last_change>=0.3: self.dirty=False;self.saved=self.p;self.writes+=1
        return (b'NV\x01'+bytes((1+2*self.dirty,0,self.p,self.saved,0))+self.writes.to_bytes(4,'little')+bytes(8)+(b'MT\x01' if self.dfu_release>=MT_RELEASE else bytes(3))+(b'TG\x01' if self.dfu_release>=TG_RELEASE else bytes(3))+(b'RG\x01' if self.dfu_release>=RGB_RELEASE else bytes(3))+(b'RS\x01' if self.dfu_release>=RGB_STAGE2_RELEASE else bytes(3))).ljust(32,b'\x00')
    def rpc(self,cmd,args=(),reply=True,timeout=1800):
        a=tuple(args); l=0 if self.forced==AUTO else self.forced; mask=(1<<(l+1))-1
        if self.dfu_release>=RGB_PROFILE_RELEASE:
            if 0xE0<=cmd<=0xEF and not hasattr(self,'profile_ram'):self.profile_init()
            mutation=cmd in (0xE6,0xE8,0xE9,0xEB) or (cmd in (0xEC,0xED) and a and a[0])
            if mutation or (cmd==0xE3 and len(a)==30):
                if len(a)!=30 or a[-2:]!=(0xA9,self.p):raise ProtocolError('RGB profile changed; refresh before writing')
                n={0xE3:0,0xE6:10,0xE8:6,0xE9:7,0xEB:9,0xEC:7,0xED:1}[cmd];a=a[:n]
        if 0xD0<=cmd<=0xD8:return self.dfu_rpc(cmd,a)
        if 0xC0<=cmd<=0xC3:return self.mt_rpc(cmd,a)
        if 0xC4<=cmd<=0xC8:return self.tg_rpc(cmd,a)
        if 0xE0<=cmd<=0xE5:return self.rgb_rpc(cmd,a)
        if 0xE6<=cmd<=0xE9:return self.fx_rpc(cmd,a)
        if 0xEA<=cmd<=0xEB:return self.power_rpc(cmd,a)
        if 0xEC<=cmd<=0xEE:return self.lighting_rpc(cmd,a)
        if cmd==0xEF:return self.pause_rpc(a)
        if cmd==NKRO_CMD:return self.nkro_rpc(a)
        if cmd==1: d=('FW '+dfu_release_text(self.dfu_release)).encode('ascii')
        elif cmd==0x68: d=bytes((self.p,mask,l))+b'KM\x01LY\x01'+bytes((self.forced,))+b'NV\x01EN\x01TS\x01CC\x01CM\x01PC\x01SC\x01\x01'
        elif cmd==0x60:
            if self.dfu_release>=RGB_PROFILE_RELEASE and a[0]!=self.p:self.profile_switch(a[0])
            self.p=a[0]; self.change(); return None
        elif cmd==0x61: self.forced=a[0]; return None
        elif cmd==0x69: d=bytes((l,mask,self.forced,self.p))+b'LY\x01'
        elif cmd==0x70: d=bytes(a)+self.maps[a].to_bytes(2,'big')
        elif cmd==0x62:
            v=a[4]*256+a[5]
            if a[:4] not in self.maps or not valid_action(v,a[1],a[2:4] in ROTARY,True,True,True,True,self.dfu_release>=NKRO_RELEASE):
                raise ProtocolError('Unsupported demo action')
            if self.maps[a[:4]]!=v:self.maps[a[:4]]=v;self.change()
            return None
        elif cmd==0x6A: return self.nv()
        elif cmd==3:
            assert a==(78,86,1);self.fx_stop();self.rgb_state=0;self.rgb_mode=0;self.reset_maps();self.p=1;self.forced=AUTO;self.saved=1;self.writes+=1;self.dirty=False
            if self.dfu_release>=RGB_DUAL_RELEASE:self.lighting_defaults();self.lighting_saved=None
            if self.dfu_release>=RGB_PROFILE_RELEASE:self.profile_init(reset=True)
            return self.nv()
        elif cmd==0x6B: self.seq+=1; d=b'TS\x01\x03'+bytes(24)+self.seq.to_bytes(4,'little')
        elif cmd in (0xB2,0xB3,0xB4):
            group=a[0] if a else 255; status=0; payload=b''
            if cmd==0xB2:
                if 0<=group<SOCD_COUNT:payload=bytes(self.groups[group])+b'\x00'
                else:status=1
            elif cmd==0xB3:
                cfg=tuple(a[1:]);
                if not 0<=group<SOCD_COUNT or not valid_socd(cfg):status=1
                elif any(i!=group and socd_overlap(cfg,other) for i,other in enumerate(self.groups)):status=2
                elif self.dfu_release>=MT_RELEASE and cfg[8]!=4 and any(e!=MT_EMPTY and tuple(e[:4]) in (cfg[:4],cfg[4:8]) for e in self.mt_slots):status=2
                elif self.dfu_release>=TG_RELEASE and cfg[8]!=4 and any(e!=TG_EMPTY and tuple(e[:4]) in (cfg[:4],cfg[4:8]) for e in self.tg_slots):status=2
                elif self.groups[group]!=cfg:self.groups[group]=cfg;self.change()
            else:
                if group==255:
                    if any(cfg!=SOCD_EMPTY for cfg in self.groups):self.groups=[SOCD_EMPTY]*SOCD_COUNT;self.change()
                elif 0<=group<SOCD_COUNT:
                    if self.groups[group]!=SOCD_EMPTY:self.groups[group]=SOCD_EMPTY;self.change()
                else:status=1
            d=bytes((status,cmd,group))+payload
        elif 0xA0<=cmd<=0xA5:
            return self.macro_rpc(cmd,a)
        else: raise ProtocolError('Unsupported demo command')
        return d.ljust(32,b'\x00')

    def mt_rpc(self,cmd,a):
        if self.dfu_release<MT_RELEASE:raise ProtocolError('Legacy firmware has no Mod Tap')
        i=a[0] if a else 255;status=0;data=MT_EMPTY
        if cmd==0xC3:data=bytes((MT_COUNT,sum(e!=MT_EMPTY for e in self.mt_slots),int(not self.dirty),0))+bytes(16)
        elif not 0<=i<MT_COUNT and not (cmd==0xC2 and i==255):status=1
        elif cmd==0xC0:data=self.mt_slots[i]
        elif self.dirty:status=4
        elif cmd==0xC1:
            cfg=bytes(a[1:])
            try:valid=mt_fields(cfg,False) is not None
            except ValueError:valid=False
            if not valid:status=1
            elif any(j!=i and e!=MT_EMPTY and e[:4]==cfg[:4] for j,e in enumerate(self.mt_slots)):status=2
            elif self.dfu_release>=TG_RELEASE and any(e!=TG_EMPTY and e[:4]==cfg[:4] for e in self.tg_slots):status=2
            elif any(g[8]!=4 and tuple(cfg[:4]) in (g[:4],g[4:8]) for g in self.groups):status=2
            else:
                if self.mt_slots[i]!=cfg:self.mt_slots[i]=cfg;self.writes+=1;self.saved=self.p
                data=cfg
        elif cmd==0xC2:
            if i==255:self.mt_slots=[MT_EMPTY]*MT_COUNT;self.writes+=1;self.saved=self.p
            elif self.mt_slots[i]!=MT_EMPTY:self.mt_slots[i]=MT_EMPTY;self.writes+=1;self.saved=self.p
        return (b'MT\x01'+bytes((cmd,i,status))+data).ljust(32,b'\x00')

    def tg_rpc(self,cmd,a):
        if self.dfu_release<TG_RELEASE:raise ProtocolError('Legacy firmware has no Toggle Key')
        i=a[0] if a else 255;status=0;data=TG_EMPTY+b'\x00'
        if not a:status=1
        elif cmd==0xC7:
            if i!=255:status=1
            else:data=bytes((TG_COUNT,sum(e!=TG_EMPTY for e in self.tg_slots),int(not self.dirty),len(self.tg_active)))+struct.pack('<II',self.tg_on,self.tg_off)
        elif cmd==0xC8:
            if i!=255:status=1
            else:self.tg_active.clear()
        elif not 0<=i<TG_COUNT and not (cmd==0xC6 and i==255):status=1
        elif cmd==0xC4:data=self.tg_slots[i]+bytes((i in self.tg_active,))
        elif self.dirty:status=4
        elif cmd==0xC5:
            cfg=bytes(a[1:])
            try:valid=tg_fields(cfg) is not None
            except ValueError:valid=False
            if not valid:status=1
            elif any(j!=i and e!=TG_EMPTY and e[:4]==cfg[:4] for j,e in enumerate(self.tg_slots)):status=2
            elif any(e!=MT_EMPTY and e[:4]==cfg[:4] for e in self.mt_slots):status=2
            elif any(g[8]!=4 and tuple(cfg[:4]) in (g[:4],g[4:8]) for g in self.groups):status=2
            else:
                if self.tg_slots[i]!=cfg:self.tg_slots[i]=cfg;self.tg_active.discard(i);self.writes+=1;self.saved=self.p
                data=cfg+bytes((i in self.tg_active,))
        elif cmd==0xC6:
            if i==255:self.tg_slots=[TG_EMPTY]*TG_COUNT;self.tg_active.clear();self.writes+=1;self.saved=self.p
            elif self.tg_slots[i]!=TG_EMPTY:self.tg_slots[i]=TG_EMPTY;self.tg_active.discard(i);self.writes+=1;self.saved=self.p
        return (b'TG\x01'+bytes((cmd,i,status))+data).ljust(32,b'\x00')

    def lighting_defaults(self):
        self.general=fx_args(4,7,80,(255,0,0),8000,1,30);self.fx_cfg=self.general;self.fx_started=time.monotonic()
        self.keypress=KEYPRESS_DEFAULT;self.power_cfg=(0,60,15,1000,300);self.fx_pixels={};self.fx_bindings={};self.light_saved=False;self.power_saved=False;self.master_on=True;self.paused=False
    def lighting_snapshot(self):
        return (self.general,self.master_on if self.dfu_release>=RGB_INDEPENDENT_RELEASE else bool(self.fx_cfg[0]),self.keypress,self.power_cfg,dict(self.fx_pixels),dict(self.fx_bindings))
    def profile_init(self,reset=False):
        if not reset and hasattr(self,'profile_ram'):return
        if not hasattr(self,'keypress'):self.lighting_defaults()
        seed=self.lighting_snapshot();self.profile_seed=seed
        self.profile_ram={p:seed for p in (1,2,3)}
        self.profile_disk={};self.profile_saved_mask=0;self.profile_rev=getattr(self,'profile_rev',0)+1
        self.profile_shared_disk=seed[3][1:];self.profile_shared_saved=False
    def profile_capture(self):
        self.profile_ram[self.p]=self.lighting_snapshot()
        if self.light_saved:self.profile_saved_mask|=1<<(self.p-1)
        else:self.profile_saved_mask&=~(1<<(self.p-1))
    def profile_load(self,p,shared):
        self.general,on,self.keypress,pc,pixels,bindings=self.profile_ram[p]
        self.power_cfg=(pc[0],*shared);self.master_on=on;self.fx_cfg=self.general if on else (0,*self.general[1:])
        self.fx_pixels=dict(pixels);self.fx_bindings=dict(bindings);self.light_saved=bool(self.profile_saved_mask&(1<<(p-1)))
        self.power_saved=self.profile_shared_saved;self.fx_started=time.monotonic();self.profile_rev+=1
    def profile_switch(self,p):
        self.profile_init();self.profile_capture();self.profile_load(p,self.power_cfg[1:])
    def profile_save(self,all_profiles=False):
        self.profile_capture();self.profile_shared_disk=self.power_cfg[1:];self.profile_shared_saved=True;self.power_saved=True
        for p in ((1,2,3) if all_profiles else (self.p,)):
            self.profile_disk[p]=self.profile_ram[p];self.profile_saved_mask|=1<<(p-1)
        self.light_saved=True
    def lighting_reboot(self):
        if self.dfu_release>=NKRO_RELEASE:
            self.nkro_enabled=self.nkro_target=self.nkro_disk;self.nkro_pending=False;self.nkro_rc=0;self.nkro_report=True
        if self.dfu_release>=RGB_PROFILE_RELEASE:
            self.profile_init();self.profile_ram={p:self.profile_disk.get(p,self.profile_seed) for p in (1,2,3)}
            self.profile_saved_mask=sum(1<<(p-1) for p in self.profile_disk);self.paused=False
            self.profile_load(self.p,self.profile_shared_disk);return
        if getattr(self,'lighting_saved',None) is None:self.lighting_defaults();return
        self.general,on,self.keypress,self.power_cfg,pixels,bindings=self.lighting_saved
        self.master_on=on;self.paused=False;self.fx_cfg=self.general if on else (0,*self.general[1:]);self.fx_pixels=dict(pixels);self.fx_bindings=dict(bindings);self.light_saved=True;self.power_saved=True;self.fx_started=time.monotonic()
    def lighting_rpc(self,cmd,a):
        if self.dfu_release<RGB_DUAL_RELEASE:raise ProtocolError('Legacy firmware has no dual RGB API')
        if not hasattr(self,'keypress'):self.lighting_defaults();self.lighting_saved=None
        rc=0;op=a[0] if a else 0;locked=self.dfu_state or not self.dfu_confirmed or getattr(self,'paused',False)
        if cmd==0xEC:
            if op==1:
                try:
                    cfg=keypress_args(*a[1:4],a[4:7])
                    if len(a)!=7:raise ValueError()
                    if locked:rc=-16
                    else:
                        if cfg!=self.keypress:self.light_saved=False
                        self.keypress=cfg
                except (ValueError,TypeError):rc=-22
            elif op:rc=-22
            return (b'KL\x01\xec'+bytes((*self.keypress,80,0))+bytes(4)+struct.pack('<i',rc)).ljust(32,b'\0')
        if cmd==0xEE:
            pixel=tuple(a[:3]);rgb=self.fx_pixels.get(pixel,(0,0,0));binding=self.fx_bindings.get(pixel);kind=0 if binding is None else 2 if binding[:2]==(255,255) else 1
            return (b'PX\x01\xee'+bytes((*pixel,*rgb,kind,*(binding[:2] if kind==1 else (0,0))))+bytes(3)+struct.pack('<i',rc)).ljust(32,b'\0')
        if op in (1,2,3):
            if locked:rc=-16
            elif self.dfu_release>=RGB_PROFILE_RELEASE:
                if op==2:
                    shared=self.power_cfg[1:];self.lighting_defaults();self.power_cfg=(0,*shared);self.profile_rev+=1
                self.profile_save(op==3)
            elif op==3:rc=-22
            else:
                if op==2:self.lighting_defaults()
                self.lighting_saved=self.lighting_snapshot();self.light_saved=True;self.power_saved=True
        elif op:rc=-22
        extra=b''
        if self.dfu_release>=RGB_PROFILE_RELEASE:
            self.profile_capture();extra=bytes((self.p,self.profile_saved_mask,int(self.profile_shared_saved)))+struct.pack('<I',self.profile_rev)
        return (b'RL\x01\xed'+bytes((int(self.master_on if self.dfu_release>=RGB_INDEPENDENT_RELEASE else bool(self.fx_cfg[0])),int(self.light_saved),*self.general))+struct.pack('<iB',rc,op)+extra).ljust(32,b'\0')
    def power_rpc(self,cmd,a):
        if self.dfu_release<RGB_POWER_RELEASE:raise ProtocolError('Legacy firmware has no RX01.')
        if not hasattr(self,'power_cfg'):self.power_cfg=(0,60,15,1000,300);self.power_saved=False
        rc=0
        if cmd==0xEB:
            try:
                if len(a)!=9 or a[-1]>1:raise ValueError()
                cfg=(a[0],*struct.unpack('<HBHH',bytes(a[1:8])))
                power_args(*cfg,a[-1])
                if self.dfu_state or not self.dfu_confirmed:rc=-16
                else:
                    if cfg[1:]!=self.power_cfg[1:]:
                        self.power_saved=False
                        if self.dfu_release>=RGB_PROFILE_RELEASE:self.profile_shared_saved=False
                    self.power_cfg=cfg
                    if self.dfu_release>=RGB_DUAL_RELEASE and hasattr(self,'keypress'):
                        self.light_saved=False
                        if a[-1]:
                            if self.dfu_release>=RGB_PROFILE_RELEASE:self.profile_save()
                            else:self.lighting_saved=self.lighting_snapshot();self.light_saved=True
                    if a[-1]:self.power_saved=True
            except (ValueError,struct.error):rc=-22
        reverse,timeout,pct,down,up=self.power_cfg
        active=self.fx_active();effective=self.fx_cfg[2]*256 if active else 0
        d=bytearray(b'RX\x01'+bytes((cmd,reverse))+struct.pack('<HBHHHBBiHHHBBI',timeout,pct,down,up,effective,0,self.fx_cfg[8] if active else 0,rc,self.fx_cfg[9]*100 if active else 0,20 if active else 0,2 if active else 0,0,int(self.power_saved),0))
        return bytes(d)
    def pause_rpc(self,a):
        if self.dfu_release<RGB_INDEPENDENT_RELEASE:raise ProtocolError('Legacy firmware has no pause API')
        op=a[0] if a else 255;rc=0
        if op not in (0,1,2):rc=-22
        elif op and (not self.dfu_confirmed or self.dfu_state or self.dfu_manifest):rc=-16
        elif op==1:self.paused=True;self.rgb_state=0;self.rgb_mode=0
        elif op==2:self.paused=False
        return (b'RP\x01\xef'+bytes((int(self.paused),int(not self.fx_active() and self.rgb_state==0)))+bytes(10)+struct.pack('<i',rc)).ljust(32,b'\0')
    def fx_stop(self):
        if hasattr(self,'keypress') and (self.fx_cfg[0] or getattr(self,'master_on',False)):self.light_saved=False
        self.master_on=False
        self.fx_cfg=(0,*self.fx_cfg[1:]);self.fx_deadline=0
    def fx_active(self):
        if self.dfu_release>=RGB_INDEPENDENT_RELEASE:return getattr(self,'master_on',False) and not getattr(self,'paused',False)
        if self.dfu_release<RGB_PERSIST_RELEASE and self.fx_cfg[0] and time.monotonic()>=self.fx_deadline:self.fx_stop()
        return bool(self.fx_cfg[0])
    def fx_rpc(self,cmd,a):
        if self.dfu_release<FX_RELEASE:raise ProtocolError('Legacy firmware has no FX01.')
        rc=0;active=self.fx_active();now=time.monotonic()
        if self.rgb_state==4 and now>=self.rgb_deadline:self.rgb_state=0;self.rgb_mode=0
        if cmd==0xE6 and a and a[0]==0 and (self.dfu_release<RGB_INDEPENDENT_RELEASE or len(a)!=10 or not a[1]):self.fx_stop()
        elif cmd!=0xE7:
            if self.dfu_state or not self.dfu_confirmed or getattr(self,'paused',False):rc=-16
            else:
                try:
                    if cmd==0xE6:
                        mode,scope,pct,r,g,b,lo,hi,fast,fps=a
                        fx_args(mode,scope,pct,(r,g,b),lo|(hi<<8),fast,fps,100 if self.dfu_release>=PHYSICAL_FX_RELEASE else 25)
                        if self.rgb_state or (not active and self.tg_active) or (active and fast!=self.fx_cfg[8] and self.dfu_release<RGB_POWER_RELEASE):rc=-16
                        else:
                            if self.dfu_release>=RGB_DUAL_RELEASE:
                                if not hasattr(self,'keypress'):self.lighting_defaults();self.lighting_saved=None
                                if self.general!=a or not self.master_on or self.dfu_release<RGB_RESUME_RELEASE:self.light_saved=False
                                self.general=a;self.master_on=True
                            self.fx_cfg=a;self.fx_deadline=now+60 if self.dfu_release<RGB_PERSIST_RELEASE else 0
                            if not active:self.fx_started=now
                    elif cmd==0xE8:
                        fx_pixel_args(a[:3],a[3:]);self.fx_pixels[a[:3]]=a[3:]
                        if hasattr(self,'keypress'):self.light_saved=False
                    elif cmd==0xE9:
                        fx_bind_args(a[:3],a[3:5],a[5:]);self.fx_bindings[a[:3]]=a[3:]
                        if hasattr(self,'keypress'):self.light_saved=False
                except (ValueError,TypeError):rc=-22
        mode,scope,pct,r,g,b,lo,hi,fast,fps=self.fx_cfg;active=self.fx_active()
        if self.dfu_release>=RGB_INDEPENDENT_RELEASE and not active:mode=0
        data=bytearray(b'FX\x01'+bytes((cmd,2 if active else 0,mode,scope,pct,r,g,b,fps,lo,hi,fast,100 if self.dfu_release>=PHYSICAL_FX_RELEASE else 25)))
        data.extend(struct.pack('<iiIHH',rc,0,max(0,int((now-self.fx_started)*fps))+1 if active else 0,2 if active else 0,0))
        return bytes(data)
    def rgb_rpc(self,cmd,a):
        if self.dfu_release<RGB_RELEASE or (cmd==0xE4 and self.dfu_release<RGB_STAGE2_RELEASE) or (cmd==0xE5 and self.dfu_release<RGB_FIX_RELEASE):raise ProtocolError('Legacy firmware has no requested RGB mode')
        now=time.monotonic();rc=0
        if self.rgb_state==4 and now>=self.rgb_deadline:self.rgb_state=0;self.rgb_mode=0
        if cmd==0xE3:
            if not getattr(self,'paused',False):self.fx_stop()
            self.rgb_state=0;self.rgb_error=0;self.rgb_mode=0
        elif cmd in (0xE1,0xE2,0xE4,0xE5):
            if not self.dfu_confirmed or self.dfu_state or self.tg_active or self.fx_active():rc=-16
            elif cmd==0xE2 and (len(a)!=6 or a[0] not in (0,1,2) or not 1<=a[1]<=(6 if a[0]==2 else 12) or not 1<=a[2]<=6 or not any(a[3:]) or any(not 0<=x<=255 for x in a[3:])):rc=-22
            else:
                if cmd==0xE4:
                    try:
                        if len(a)!=5:raise ValueError('Length')
                        rgb_static_args(a[0],a[1:4],a[4],100 if self.dfu_release>=PHYSICAL_FX_RELEASE else 25)
                    except ValueError:rc=-22
                    if not rc and self.dfu_release>=RGB_PERSIST_RELEASE and rgb_static_load(a[0],a[1:4],a[4])>RGB_LOAD_LIMIT:rc=-34
                if cmd==0xE5:
                    try:
                        if len(a)!=5:raise ValueError('Length')
                        rgb_multi_args(a[0],a[1],a[2:5])
                    except ValueError:rc=-22
                if not rc:
                    self.rgb_ack=11;self.rgb_media=0x6f;self.rgb_error=0
                    self.rgb_mode=1 if cmd==0xE4 else 2 if cmd==0xE5 else 0
                    if cmd==0xE1:self.rgb_state=0
                    elif cmd==0xE4:self.rgb_pixel=(255,a[0],a[4],*a[1:4]);self.rgb_state=4;self.rgb_deadline=now+60
                    elif cmd==0xE5:self.rgb_pixel=(a[0],a[1],0,*a[2:5]);self.rgb_state=4;self.rgb_deadline=now+15
                    else:self.rgb_pixel=a;self.rgb_state=4;self.rgb_deadline=now+15
        flags=1+(0 if self.rgb_state==4 else 2)+(8 if self.rgb_state==4 else 0)
        data=bytearray(32);data[:15]=b'RG\x01'+bytes((cmd,self.rgb_state,flags,self.rgb_ack,self.rgb_media,*self.rgb_pixel,16 if self.dfu_release>=RGB_PERSIST_RELEASE else 8 if self.dfu_release>=RGB_BOOST_RELEASE else 4))
        data[15]=self.rgb_mode
        struct.pack_into('<iiI',data,16,rc,self.rgb_error,max(0,int((self.rgb_deadline-now)*1000)) if self.rgb_state==4 else 0)
        if self.rgb_mode:struct.pack_into('<H',data,28,rgb_scope_count(self.rgb_pixel[1]) if self.rgb_mode==1 else self.rgb_pixel[1])
        data[31]=int(self.dfu_release>=RGB_FIX_RELEASE)
        data[30]=(100 if self.dfu_release>=PHYSICAL_FX_RELEASE else 25) if self.dfu_release>=RGB_STAGE2_RELEASE else 0
        if self.fx_active():data[4]=4;data[5]=9;data[15]=3
        return bytes(data)

    def dfu_rpc(self,cmd,a):
        # DEMO ONLY: no signature verification, flash access or OS reboot.
        rc=0;reboot=False
        if cmd==0xD1:
            if self.dfu_state or not self.dfu_confirmed or a[0]!=len(self.dfu_manifest) or len(a)!=2+a[1] or len(self.dfu_manifest)+a[1]>116:rc=-22
            else:self.dfu_manifest.extend(a[2:])
        elif cmd==0xD2:
            if len(self.dfu_manifest)!=116 or self.dfu_state or not self.dfu_confirmed:rc=-22
            else:
                _,target,size,version,counter,_=struct.unpack_from('<4sIIII32s',self.dfu_manifest)
                if target!=DFU_TARGET or version<DFU_MIN_RELEASE or version==self.dfu_release or (version<self.dfu_release and self.dfu_release<0x00020510) or not 0<size<=DFU_LIMIT or counter!=version:rc=-22
                else:self.dfu_next=version;self.dfu_size=size;self.dfu_image.clear();self.dfu_state=1
        elif cmd==0xD3:
            offset=int.from_bytes(bytes(a[:4]),'little');n=a[4]
            if self.dfu_state!=1 or offset!=len(self.dfu_image) or not 1<=n<=16 or len(a)!=5+n or offset+n>self.dfu_size:rc=-22
            else:self.dfu_image.extend(a[5:])
        elif cmd==0xD4:
            if self.dfu_state!=1 or len(self.dfu_image)!=self.dfu_size or hashlib.sha256(self.dfu_image).digest()!=self.dfu_manifest[20:52]:rc=-74
            else:self.dfu_state=3;self.dfu_manifest.clear()
        elif cmd==0xD5:
            if self.dfu_state!=3:rc=-1
            else:self.dfu_state=5;self.dfu_swap=2
        elif cmd==0xD6:
            if self.dfu_state not in (0,1,2,3,6):rc=-1
            else:self.dfu_state=0;self.dfu_manifest.clear();self.dfu_image.clear();self.dfu_size=0
        elif cmd==0xD7:
            if self.dfu_confirmed or self.dfu_swap!=4:rc=-1
            else:
                self.dfu_confirmed=True;self.dfu_swap=1
                if self.dfu_release>=RGB_INDEPENDENT_RELEASE:self.lighting_reboot()
        elif cmd==0xD8:
            if self.dfu_swap==2 and self.dfu_state==5 or not self.dfu_confirmed and self.dfu_swap==4:reboot=True
            else:rc=-1
        d=bytearray(b'DF\x01'+bytes((cmd,)))+bytearray(struct.pack('<iBBBBIIIII',rc,self.dfu_state,1+2*self.dfu_confirmed+4*(not self.dfu_confirmed)+8+16*(not self.tg_active and self.rgb_state==0 and not self.fx_active())+32*reboot+DFU_FLAG_DOWNGRADE*(self.dfu_release>=0x00020510),len(self.dfu_manifest),self.dfu_swap,len(self.dfu_image),self.dfu_size,self.dfu_release,DFU_LIMIT,DFU_TARGET))
        if reboot:
            self.tg_active.clear();self.fx_stop();self.paused=False;self.rgb_state=0;self.rgb_mode=0
            if self.dfu_confirmed:self.dfu_old=self.dfu_release;self.dfu_release=self.dfu_next;self.dfu_confirmed=False;self.dfu_swap=4
            else:self.dfu_release=self.dfu_old;self.dfu_confirmed=True;self.dfu_swap=1
            self.dfu_state=0;self.dfu_manifest.clear();self.dfu_image.clear();self.dfu_size=0
        return bytes(d)

    def macro_rpc(self,cmd,a):
        # Demo models committed and staged slots; does not inject OS keys.
        d=bytearray(32);d[:3]=bytes((0xFA,cmd,a[0]));i=a[0]
        if cmd==0xA5:
            d[3]=255;d[7]=255 if self.macro_stage is None else self.macro_stage[0];return bytes(d)
        at=29 if cmd==0xA1 else 5 if cmd==0xA2 else 4
        if not 0<=i<10:d[at]=1;return bytes(d)
        slot=self.macros[i]
        if cmd==0xA0:d[3]=len(slot);d[5]=255;d[6]=255 if self.macro_stage is None else self.macro_stage[0]
        elif cmd==0xA1:
            start,n=a[1:3];chunk=slot[start:start+n];d[3]=start;d[4]=len(chunk)
            d[5:5+6*len(chunk)]=b''.join(map(macro_bytes,chunk))
        elif cmd==0xA3:self.macros[i]=[]
        elif cmd==0xA4:
            op=a[1];d[3]=op
            if op==0:
                if self.macro_stage is not None:d[4]=3
                else:self.macro_stage=(i,list(slot))
            elif self.macro_stage is None or self.macro_stage[0]!=i:d[4]=2
            else:
                stage=self.macro_stage[1]
                if op==1:
                    if not all(map(macro_valid,stage)):d[4]=1
                    else:self.macros[i]=list(stage);self.macro_stage=None
                elif op==2:self.macro_stage=None
                elif op==3:
                    start,n=a[2:4];stage[start:start+n]=[macro_decode(bytes(a[4+j*6:10+j*6])) for j in range(n)]
                else:d[4]=1
        else:
            step,field=a[1:3];d[3:5]=bytes((step,field))
            if self.macro_stage is None or self.macro_stage[0]!=i:d[5]=2
            else:
                stage=self.macro_stage[1];val=a[3]
                if field==4:
                    if val>180:d[5]=1
                    else:stage[:]=stage[:val]+[MACRO_EMPTY]*max(0,val-len(stage))
                elif step>=len(stage):d[5]=1
                elif field==5:stage[step]=MACRO_EMPTY
                elif field in (0,1,2,3):
                    values=list(stage[step]);values[(3,0,1,2)[field]]=val|a[4]<<8 if field in (0,2) else val;stage[step]=tuple(values)
                else:d[5]=1
        return bytes(d)


def decode_bt_host(d,slot):
    if len(d)!=32 or d[:4]!=b'BTH\x01' or d[4]!=slot:raise ProtocolError('Invalid BT host reply')
    flags=d[5]
    if flags==128:raise ProtocolError(f'BT{slot} host metadata rc={int.from_bytes(d[8:12],"little",signed=True)}')
    n=d[7]
    if flags&~15 or n>18 or bool(flags&8)!=bool(n) or (flags&14 and not flags&1) or (flags&4 and not flags&8):
        raise ProtocolError('Invalid BT host flags/name length')
    try:name=d[14:14+n].decode('utf-8','strict')
    except UnicodeError as e:raise ProtocolError('Invalid BT host name') from e
    return dict(slot=slot,paired=bool(flags&1),connected=bool(flags&2),manual=bool(flags&4),name=name,
                addr_type=d[6],addr=bytes(d[8:14]),address=':'.join(f'{v:02X}' for v in d[8:14][::-1]) if flags&1 else '--')

def bt_name_bytes(name,truncate=False):
    name=name.strip()
    if truncate:
        while len(name.encode('utf-8'))>18:name=name[:-1]
    raw=name.encode('utf-8')
    if not raw or len(raw)>18 or any(x<32 or x==127 for x in raw):raise ProtocolError('Host name must be 1–18 UTF-8 bytes without control characters')
    return raw

class Client:
    def __init__(self,transport,emit=lambda *a:None,target='Auto'):
        if target not in CONNECT_TARGETS:raise ValueError('Invalid connection target')
        self.target=target;self.wireless_debug_seen=False;self.wireless=False;self.power_telemetry_supported=False;self.factory_probe_supported=False
        self.t=transport; self.diagnostic=target=='JP_WIRELESS' or bool(getattr(transport,'diagnostic',False)); self.profile_supported=False; self.power_supported=False; self.dual_supported=False; self.emit=emit; self.decoder=Decoder(); self.caps={};self.closed=False;self.dfu=None;self.mt_supported=False;self.tg_supported=False;self.rgb_supported=False;self.rgb_static_supported=False;self.fx_supported=False;self.independent_supported=False;self.dfu_native_pause=False;self.dfu_rgb_snapshot=None;self.nkro_supported=False
    def pump(self):
        for packet in self.t.debug_packets():
            try:
                for line in self.decoder.feed(packet):
                    if line.startswith(('[WIRELESS_GPIO]','[WIRELESS_POWER]')) or '[BOOT] sku=JP_WIRELESS;' in line:
                        self.wireless_debug_seen=True
                    self.emit('debug',line)
            except ProtocolError as e: self.emit('debug','[HOST] WARN '+str(e))
    def rpc(self,cmd,args=(),**kw):
        if self.closed: raise TransportError('Disconnected')
        if self.diagnostic and cmd not in (1,2,POWER_TELEMETRY_CMD,*range(0xD0,0xD9)):
            raise ProtocolError('Command unavailable in Wireless GPIO diagnostic firmware')
        args=tuple(args)
        if getattr(self,'profile_supported',False) and (cmd in (0xE3,0xE6,0xE8,0xE9,0xEB) or (cmd in (0xEC,0xED) and args and args[0])):
            expected=getattr(self,'edit_profile',None) or self.caps.get('profile')
            if expected not in (1,2,3):raise ProtocolError('Read active RGB Profile before editing.')
            args=(*args,*([0]*(28-len(args))),0xA9,expected)
        d=self.t.rpc(cmd,args,**kw)
        # BLE bulk reads must not add one extra ATT read for every data request.
        now=time.monotonic()
        if not getattr(self.t,'bluetooth',False) or now>=getattr(self,'next_ble_pump',0):
            self.pump();self.next_ble_pump=time.monotonic()+.20
        return d
    def connect(self):
        self.wireless_channels_supported=False;self.ble_config_supported=False;self.batch_supported=False;self.bitmap_supported=False;self.bt_host_supported=False
        self.power_telemetry_supported=False;self.factory_probe_supported=False
        self.emit('power_telemetry_capability',(False, "Bluetooth BT"+str(self.t.slot) if getattr(self.t,"bluetooth",False) else "USB HID"))
        d=self.rpc(1).split(b'\x00',1)[0].decode('ascii','strict')
        if not re.fullmatch(r'FW [0-9]+(?:\.[0-9]+){2,5}',d): raise ProtocolError('Unexpected firmware version: '+d)
        if tuple(map(int,d[3:].split('.')))>=(0,3,0,4):
            cap=self.rpc(2)
            if len(cap)!=32 or cap[:4]!=b'CAP\x01' or any(x not in (0,1) for x in cap[4:7]) or (cap[6] and not cap[5]):
                raise ProtocolError('Invalid firmware capability reply')
            self.wireless=bool(cap[4]);self.diagnostic=not bool(cap[5])
            self.batch_supported=bool(cap[5] and cap[11]==1);self.bitmap_supported=bool(cap[5] and cap[12]==1)
            self.wireless_channels_supported=bool(self.wireless and cap[5] and cap[8]==1)
            self.ble_config_supported=bool(self.wireless and cap[5] and cap[10]==1)
            self.bt_host_supported=bool(self.ble_config_supported and cap[13]==1)
            if getattr(self.t,'bluetooth',False):
                self.emit('debug','[BLE_PERF] path='+('NOTIFY' if getattr(self.t,'fast_enabled',False) else 'LEGACY')+' MTU='+str(self.t.fast_mtu() if hasattr(self.t,'fast_mtu') else 23))
                if not self.ble_config_supported:raise ProtocolError('BLE configuration is not supported')
                b=self.rpc(4)
                if b[:4]!=b'BND\x01' or b[8]!=self.t.slot:raise ProtocolError('Bluetooth channel mismatch')
            elif self.ble_config_supported:
                b=self.rpc(4)
                if b[:4]==b'BND\x01':
                    self.emit('debug','[BT_BONDS] slots='+','.join(str(x) for x in b[4:8])+' live='+str(int.from_bytes(b[12:16],'little',signed=True))+' persisted='+str(int.from_bytes(b[16:20],'little',signed=True)))
            self.factory_probe_supported=bool(cap[5] and cap[9]==1 and tuple(map(int,d[3:].split('.'))) >= (0,3,0,34))
            self.power_telemetry_supported=bool(self.wireless and cap[7]==1 and tuple(map(int,d[3:].split('.'))) >= (0,3,0,29))
            self.emit('power_telemetry_capability',(self.power_telemetry_supported, "Bluetooth BT"+str(self.t.slot) if getattr(self.t,"bluetooth",False) else "USB HID"))
            detected='JP_WIRELESS' if self.wireless else 'JP_WIRE'
            if self.target not in ('Auto',detected):raise ProtocolError('Select '+detected+' in Target')
            self.target=detected;self.emit('resolved_target',detected)
        else:
            if self.target=='Auto' and not self.diagnostic and tuple(map(int,d[3:].split('.')))>=(0,3,0,1):
                # Both SKUs share this version and VID/PID; Windows can retain old product strings.
                # Look for the live Wireless-only GPIO records before attempting any Profile command.
                end=time.monotonic()+2.3
                while not self.wireless_debug_seen and time.monotonic()<end:
                    self.pump();time.sleep(.025)
                if not self.wireless_debug_seen:
                    product=getattr(self.t,'product','') or '(unknown)'
                    raise ProtocolError(f'FW {d[3:]} uses a shared USB identity ({product}). Select JP_WIRE or JP_WIRELESS in Target, then Connect.')
            if self.target=='JP_WIRE' and (self.diagnostic or self.wireless_debug_seen):
                raise ProtocolError('Wireless firmware detected. Select JP_WIRELESS in Target, then Connect.')
            if self.wireless_debug_seen:self.diagnostic=True
            self.wireless=self.diagnostic
        if self.diagnostic:
            self.dfu_info()
            self.emit('diagnostic_connected',d[3:])
            return None
        self.lock_supported=tuple(int(x) for x in d[3:].split('.'))>=(0,3,0,23)
        self.fx_supported=tuple(int(x) for x in d[3:].split('.'))>=(0,2,5,22)
        self.power_supported=tuple(int(x) for x in d[3:].split('.'))>=(0,2,5,26)
        self.dual_supported=tuple(int(x) for x in d[3:].split('.'))>=(0,2,5,27)
        self.independent_supported=tuple(int(x) for x in d[3:].split('.'))>=(0,2,5,28)
        self.profile_supported=tuple(int(x) for x in d[3:].split('.'))>=(0,2,5,29)
        self.nkro_supported=tuple(int(x) for x in d[3:].split('.'))>=(0,2,5,31)
        self.edit_profile=None;self.rgb_revision=None
        self.dfu_rgb_snapshot=None;self.dfu_native_pause=False
        p=self.profile()
        if not p['storage'] or p['forced'] is None: raise ProtocolError('Requires storage-enabled v0.2.5.11 or compatible firmware')
        self.emit('connected',(d[3:],p)); self.emit('nv',self.nv())
        if tuple(int(x) for x in d[3:].split('.'))>=(0,2,5,14):self.dfu_info()
        if self.nkro_supported:self.nkro_status()
        return p
    def bt_host_get(self,slot):
        if not self.bt_host_supported:raise ProtocolError('BT Host Information requires FW v0.3.0.45 or newer')
        return decode_bt_host(self.rpc(5,(slot,)),slot)
    def bt_host_set(self,slot,mode,name,expected):
        if not self.dfu or not self.dfu['confirmed'] or self.dfu['state'] or self.dfu['reboot']:
            raise ProtocolError('Host names are read-only during DFU or trial boot')
        raw=b'' if mode==2 else bt_name_bytes(name,mode==0)
        current=self.bt_host_get(slot)
        if not current['paired'] or (current['addr_type'],current['addr'])!=expected:
            raise ProtocolError('BT bond changed; refresh Host Information before editing')
        d=decode_bt_host(self.rpc(6,(slot,mode,current['addr_type'],*current['addr'],len(raw),*raw),timeout=6000),slot)
        if (d['addr_type'],d['addr'])!=expected or not d['paired']:raise ProtocolError('Host identity changed')
        if mode==1 and (not d['manual'] or d['name']!=raw.decode('utf-8')):raise ProtocolError('Host alias readback mismatch')
        if mode==2 and d['name']:raise ProtocolError('Host alias clear readback mismatch')
        return d
    def bt_hosts(self,auto=False):
        rows=[self.bt_host_get(i) for i in range(1,5)]
        if auto and getattr(self.t,'bluetooth',False) and self.dfu and self.dfu['confirmed'] and not self.dfu['state'] and not self.dfu['reboot']:
            i=self.t.slot-1;d=rows[i]
            if d['paired'] and d['connected'] and not d['manual']:
                name=bt_name_bytes(socket.gethostname(),True).decode('utf-8')
                if name!=d['name']:rows[i]=self.bt_host_set(i+1,0,name,(d['addr_type'],d['addr']))
        self.emit('bt_hosts',rows)
        return rows
    def power_telemetry(self):
        if not self.power_telemetry_supported:return None
        try:return decode_power_report(self.t.rpc(POWER_TELEMETRY_CMD) if getattr(self.t,'bluetooth',False) else self.rpc(POWER_TELEMETRY_CMD))
        except ValueError as e:raise ProtocolError(str(e)) from e
    def profile(self):
        p=decode_profile(self.rpc(0x68));p['nkro']=self.nkro_supported;p['wireless_channels']=getattr(self,'wireless_channels_supported',False);self.caps=p;return p
    def nv(self):
        n=decode_nv(self.rpc(0x6A));self.mt_supported=n['modtap'];self.tg_supported=n['toggle'];self.rgb_supported=n['rgb'];self.rgb_static_supported=n['rgb_static'];return n
    def nkro_status(self):
        if not self.nkro_supported:raise ProtocolError('NKRO control requires FW v0.2.5.31 or newer')
        d=decode_nkro(self.rpc(NKRO_CMD,(0,)));self.emit('nkro_status',d);return d
    def nkro_set(self,enabled,timeout=22):
        if not self.nkro_supported:raise ProtocolError('NKRO control requires FW v0.2.5.31 or newer')
        # One explicit SET; poll the device-owned idle/write/readback state.
        # Do not repeat a SET after an ambiguous transport timeout.
        d=decode_nkro(self.rpc(NKRO_CMD,(1,int(bool(enabled)))));self.emit('nkro_status',d)
        end=time.monotonic()+timeout
        while d['pending'] and not d['rc']:
            if d['target']!=bool(enabled):raise ProtocolError('NKRO request changed on keyboard; refresh')
            if time.monotonic()>=end:raise ProtocolError('NKRO request pending: release all keys and Toggle latches; keep USB connected and inspect status')
            time.sleep(.15);d=self.nkro_status()
        if d['rc'] or not d['saved'] or d['enabled']!=bool(enabled):raise ProtocolError(f'NKRO setting not saved/verified (rc={d["rc"]}); refresh actual status')
        self.emit('nkro_result','NKRO '+('enabled' if enabled else 'disabled')+' | Saved / verified'+(' | Host Boot Protocol overrides' if not d['report'] else ''))
        return d
    def read_key(self,p,l,r,s):
        a=(p,l,r,s);d=self.rpc(0x70,a)
        if d[:4]!=bytes(a): raise ProtocolError(f'Readback mismatch P{p} L{l} R{r} S{s}')
        return int.from_bytes(d[4:6],'big')
    def set_key(self,p,l,r,s,v):
        if (r,s) not in BY_POS or (r,s) in ROTARY and not self.caps['rotary'] or not valid_action(v,l,(r,s) in ROTARY,self.caps.get('brightness',False),self.caps.get('consumer_full',False),self.caps.get('profile_direct',False),self.caps.get('macro',False),self.caps.get('nkro',False),self.caps.get('wireless_channels',False)): raise ProtocolError('Unsupported remap action or coordinate; check firmware capability (CM01 media / PC01 direct profile).')
        self.rpc(0x62,(p,l,r,s,v>>8,v&255),reply=False)
        if self.read_key(p,l,r,s)!=v: raise ProtocolError(f'Write not verified P{p} L{l} R{r} S{s}')
    def positions(self): return PHYSICAL+ROT_POS if self.caps.get('rotary') else PHYSICAL
    def read_map(self,p,l,progress=True):
        out={}; coords=self.positions()
        if getattr(self,'batch_supported',False):
            for i in range(0,len(coords),12):
                chunk=coords[i:i+12];packed=[r*8+s for r,s in chunk];tag=0
                for x in packed:tag=(tag*31+x)&0xffff
                d=self.rpc(0x71,(p,l,len(chunk),*packed))
                if len(d)!=32 or d[:8]!=b'KB\x01'+bytes((p,l,len(chunk)))+tag.to_bytes(2,'little'):
                    raise ProtocolError('Keymap batch readback mismatch')
                for j,(r,s) in enumerate(chunk):out[(p,l,r,s)]=int.from_bytes(d[8+2*j:10+2*j],'big')
                if progress:self.emit('progress',(i+len(chunk),len(coords),f'Reading P{p} L{l} (batch)'))
        else:
            for i,(r,s) in enumerate(coords):
                out[(p,l,r,s)]=self.read_key(p,l,r,s)
                if progress and (i%12==0 or i+1==len(coords)):self.emit('progress',(i+1,len(coords),f'Reading P{p} L{l}'))
        return out
    def switch(self,p,force):
        current=self.profile()
        if current['profile']!=p:self.rpc(0x60,(p,),reply=False)
        if current['forced']!=force:self.rpc(0x61,(force,),reply=False)
        actual=self.profile()
        if actual['profile']!=p or actual['forced']!=force:raise ProtocolError('Profile/layer switch readback mismatch')
        self.emit('active',actual);self.emit('nv',self.nv());return actual
    def load(self,p,l):
        data=self.read_map(p,l);self.emit('map',(p,l,data)); return data
    def wait_saved(self,timeout=22):
        end=time.monotonic()+timeout
        while True:
            n=self.nv();self.emit('nv',n)
            if not n['ready'] or n['blocked'] or n['result']:raise ProtocolError('Storage unavailable / blocked')
            if not n['dirty'] and not n['error'] and n['saved']==n['active']:return n
            if time.monotonic()>=end:raise ProtocolError('RAM readback completed but storage not confirmed; keep USB connected, release keys and check Storage Status')
            time.sleep(.25);self.pump()
    def write_all(self,drafts):
        # Draft values are (original readback, requested value). Preflight all
        # affected maps, then verify each change and reread each entire map.
        n=self.nv(); self.emit('nv',n)
        if not n['ready'] or n['blocked'] or n['error']:raise ProtocolError('Storage not ready for write')
        maps={}; scopes=sorted({k[:2] for k in drafts}); total=len(drafts); done=0
        for p,l in scopes:
            d=self.read_map(p,l,False);maps.update(d)
        for k,(old,new) in drafts.items():
            if k not in maps or maps[k] not in (old,new):raise ProtocolError(f'External change at {k}; read map and restage before writing')
            if not valid_action(new,k[1],k[2:] in ROTARY,self.caps.get('brightness',False),self.caps.get('consumer_full',False),self.caps.get('profile_direct',False),self.caps.get('macro',False),self.caps.get('nkro',False),self.caps.get('wireless_channels',False)):raise ProtocolError(f'Unsupported action at {k}; check firmware capability (CM01 media / PC01 direct profile)')
        for k,(_,new) in sorted(drafts.items()):
            if maps[k]!=new:self.set_key(*k,new)
            maps[k]=new;done+=1;self.emit('progress',(done,total,'Writing / verifying remap'))
        for p,l in scopes:
            actual=self.read_map(p,l,False)
            if any(actual[k]!=maps[k] for k in actual):raise ProtocolError(f'Whole-map verification mismatch P{p} L{l}')
            self.emit('map',(p,l,actual))
        # Unchanged draft after a previous partial attempt can already be saved.
        self.wait_saved();self.emit('committed',tuple(drafts));return done
    def require_socd(self):
        if not self.caps.get('socd'):raise ProtocolError('SOCD requires SC01-capable firmware v0.2.5.12 or newer.')
    def socd_get(self,group):
        self.require_socd()
        if not 0<=group<SOCD_COUNT:raise ProtocolError('SOCD group must be 0..119')
        return socd_reply(self.rpc(0xB2,(group,)),0xB2,group)
    def socd_read_all(self):
        self.require_socd(); result={}
        for group in range(SOCD_COUNT):
            result[group]=self.socd_get(group)
            if group%10==0 or group==SOCD_COUNT-1:self.emit('progress',(group+1,SOCD_COUNT,'Reading SOCD'))
        self.emit('socd_all',result);return result
    def socd_preflight(self):
        self.require_socd();n=self.nv();self.emit('nv',n)
        if not n['ready'] or n['blocked'] or n['error']:raise ProtocolError('Storage not ready for SOCD write.')
    def socd_saved(self):
        n=self.nv();self.emit('nv',n)
        if not n['ready'] or n['blocked'] or n['error'] or n['result']:raise ProtocolError('SOCD storage error')
        # Cleared/unchanged settings on blank storage already match defaults.
        if n['dirty'] or n['saved']:self.wait_saved()
    def socd_set(self,group,cfg):
        self.socd_preflight();cfg=tuple(cfg)
        if not 0<=group<SOCD_COUNT or not valid_socd(cfg):raise ProtocolError('Select two distinct physical keys and valid profile/layer/mode.')
        socd_reply(self.rpc(0xB3,(group,*cfg)),0xB3,group)
        actual=self.socd_get(group)
        if actual[0]!=cfg:raise ProtocolError('SOCD SET readback mismatch')
        self.socd_saved();self.emit('socd_group',(group,*actual));return actual
    def socd_clear(self,group):
        self.socd_preflight()
        if group!=255 and not 0<=group<SOCD_COUNT:raise ProtocolError('Invalid SOCD clear group')
        socd_reply(self.rpc(0xB4,(group,)),0xB4,group)
        if group==255:
            result=self.socd_read_all()
            if any(cfg!=SOCD_EMPTY for cfg,flags in result.values()):raise ProtocolError('SOCD CLEAR ALL readback mismatch')
        else:
            actual=self.socd_get(group)
            if actual[0]!=SOCD_EMPTY:raise ProtocolError('SOCD CLEAR readback mismatch')
        self.socd_saved()
        if group!=255:self.emit('socd_group',(group,*actual))
        self.emit('socd_result', 'All 120 groups cleared and storage verified.' if group==255 else f'Group {group} cleared and storage verified.')
    def mt_request(self,cmd,slot=255,data=()):
        if not self.mt_supported:raise ProtocolError('Mod Tap needs MT01-capable firmware v0.2.5.17 or later.')
        return mt_reply(self.rpc(cmd,(slot,*data),timeout=12000 if cmd in (0xC1,0xC2) else 3000),cmd,slot)
    def mt_info(self):
        info=self.mt_request(0xC3);self.emit('mt_info',info);return info
    def mt_get(self,slot):
        if not 0<=slot<MT_COUNT:raise ProtocolError('Mod Tap slot must be 0..127')
        return self.mt_request(0xC0,slot)
    def slot_bitmap(self,kind):
        d=self.rpc(0x72,(kind,))
        if len(d)!=32 or d[:4]!=b'SB\x01'+bytes((kind,)) or d[5]!=1:
            raise ProtocolError('Slot bitmap unavailable or invalid')
        bits={i for i in range(128) if d[6+i//8]&(1<<(i%8))}
        if len(bits)!=d[4]:raise ProtocolError('Slot bitmap count mismatch')
        return bits
    def mt_read_all(self):
        entries={}
        if getattr(self,'bitmap_supported',False):
            used=self.slot_bitmap(0)
            entries={i:MT_EMPTY for i in range(MT_COUNT)}
            for i in sorted(used):entries[i]=self.mt_get(i)
            if any(entries[i]==MT_EMPTY for i in used) or self.slot_bitmap(0)!=used:
                raise ProtocolError('Mod Tap changed during read; read again')
            self.emit('mt_all',entries);self.mt_info();return entries
        info=self.mt_info()
        if info['ready'] and not info['count']:
            entries={i:MT_EMPTY for i in range(MT_COUNT)}
            self.emit('mt_all',entries);return entries
        for i in range(MT_COUNT):
            entries[i]=self.mt_get(i)
            if i%16==0 or i==MT_COUNT-1:self.emit('progress',(i+1,MT_COUNT,'Reading Mod Tap'))
        self.emit('mt_all',entries);self.mt_info();return entries
    def mt_preflight(self):
        n=self.nv();self.emit('nv',n)
        if not n['modtap'] or not n['ready'] or n['blocked'] or n['error']:raise ProtocolError('Mod Tap storage is not ready.')
        if n['dirty']:self.wait_saved()
    def mt_set(self,i,cfg):
        cfg=bytes(cfg);mt_fields(cfg);self.mt_preflight()
        if not 0<=i<MT_COUNT or cfg==MT_EMPTY:raise ProtocolError('Invalid Mod Tap slot or entry')
        if self.mt_request(0xC1,i,cfg)!=cfg or self.mt_get(i)!=cfg:raise ProtocolError('Mod Tap SET readback mismatch')
        self.emit('mt_slot',(i,cfg));self.mt_info();self.emit('mt_result',f'Slot {i}: SAVED and verified.');return cfg
    def mt_clear(self,i):
        self.mt_preflight()
        if i!=255 and not 0<=i<MT_COUNT:raise ProtocolError('Invalid Mod Tap slot')
        self.mt_request(0xC2,i)
        if i==255:
            if any(e!=MT_EMPTY for e in self.mt_read_all().values()):raise ProtocolError('Clear All readback mismatch')
        else:
            if self.mt_get(i)!=MT_EMPTY:raise ProtocolError('Clear readback mismatch')
            self.emit('mt_slot',(i,MT_EMPTY));self.mt_info()
        self.emit('mt_result','All Mod Tap bindings cleared and verified.' if i==255 else f'Slot {i} cleared; original Remap restored.')
    def tg_request(self,cmd,slot=255,data=()):
        if not self.tg_supported:raise ProtocolError('Toggle Key needs TG01-capable firmware v0.2.5.18 or later.')
        return tg_reply(self.rpc(cmd,(slot,*data),timeout=12000 if cmd in (0xC5,0xC6) else 3000),cmd,slot)
    def tg_info(self):
        info=self.tg_request(0xC7);self.emit('tg_info',info);return info
    def tg_get(self,i):
        if not 0<=i<TG_COUNT:raise ProtocolError('Toggle slot must be 0..127')
        return self.tg_request(0xC4,i)
    def tg_read_all(self):
        entries={}
        if getattr(self,'bitmap_supported',False):
            used=self.slot_bitmap(1)
            entries={i:(TG_EMPTY,False) for i in range(TG_COUNT)}
            for i in sorted(used):entries[i]=self.tg_get(i)
            if any(entries[i][0]==TG_EMPTY for i in used) or self.slot_bitmap(1)!=used:
                raise ProtocolError('Toggle Key changed during read; read again')
            self.emit('tg_all',entries);self.tg_info();return entries
        info=self.tg_info()
        if info['ready'] and not info['count']:
            entries={i:(TG_EMPTY,False) for i in range(TG_COUNT)}
            self.emit('tg_all',entries);return entries
        for i in range(TG_COUNT):
            entries[i]=self.tg_get(i)
            if i%16==0 or i==TG_COUNT-1:self.emit('progress',(i+1,TG_COUNT,'Reading Toggle Key'))
        self.emit('tg_all',entries);self.tg_info();return entries
    def tg_preflight(self):
        n=self.nv();self.emit('nv',n)
        if not n['toggle'] or not n['ready'] or n['blocked'] or n['error']:raise ProtocolError('Toggle Key storage is not ready.')
        if n['dirty']:self.wait_saved()
    def tg_set(self,i,cfg):
        cfg=bytes(cfg);tg_fields(cfg);self.tg_preflight()
        if not 0<=i<TG_COUNT or cfg==TG_EMPTY:raise ProtocolError('Invalid Toggle slot or entry')
        saved=self.tg_request(0xC5,i,cfg);read=self.tg_get(i)
        if saved[0]!=cfg or read[0]!=cfg:raise ProtocolError('Toggle SET readback mismatch')
        self.emit('tg_slot',(i,read));self.emit('nv',self.nv());self.tg_info();self.emit('tg_result',f'Slot {i}: SAVED and verified.');return read
    def tg_clear(self,i):
        self.tg_preflight()
        if i!=255 and not 0<=i<TG_COUNT:raise ProtocolError('Invalid Toggle slot')
        self.tg_request(0xC6,i)
        if i==255:
            if any(e!=(TG_EMPTY,False) for e in self.tg_read_all().values()):raise ProtocolError('Clear All readback mismatch')
        else:
            if self.tg_get(i)!=(TG_EMPTY,False):raise ProtocolError('Clear readback mismatch')
            self.emit('tg_slot',(i,(TG_EMPTY,False)));self.tg_info()
        self.emit('nv',self.nv());self.emit('tg_result','All Toggle bindings cleared and verified.' if i==255 else f'Slot {i} cleared; original Remap restored.')
    def tg_release_all(self):
        self.tg_request(0xC8)
        if self.tg_info()['active']:raise ProtocolError('Release All not verified')
        self.emit('tg_released',None);self.emit('tg_result','All Toggle latches released. Saved bindings unchanged.')
    def require_macro(self):
        if not self.caps.get('macro'):raise ProtocolError('Macro requires FW v0.2.5.13 with transaction capability.')
    def macro_request(self,cmd,args,at,echo=None,timeout=5000):
        self.require_macro();d=self.rpc(cmd,tuple(args),timeout=timeout)
        if len(d)!=32 or d[:3]!=bytes((0xFA,cmd,args[0])) or (echo is not None and d[3:3+len(echo)]!=bytes(echo)):
            raise ProtocolError('Macro reply mismatch; reconnect and read the device.')
        if d[at]:raise ProtocolError('Macro: '+{1:'Invalid parameter or step',2:'No matching edit transaction',3:'Busy: release all keys, wait for playback to finish; retry',4:'Storage write/verification failed'}.get(d[at],f'status {d[at]}'))
        return d
    def macro_info(self,i):
        if not 0<=i<10:raise ProtocolError('Macro index must be 1..10')
        d=self.macro_request(0xA0,(i,),4)
        if d[3]>180:raise ProtocolError('Invalid Macro count')
        return d[3]
    def macro_read(self,i):
        count=self.macro_info(i);steps=[]
        for start in range(0,count,4):
            n=min(4,count-start);d=self.macro_request(0xA1,(i,start,n),29,(start,))
            if d[4]!=n:raise ProtocolError('Macro count changed during read')
            steps.extend(macro_decode(d[5+j*6:11+j*6]) for j in range(n))
        if self.macro_info(i)!=count:raise ProtocolError('Macro count changed during read')
        return steps
    def macro_status(self,cancel=False):
        d=self.macro_request(0xA5,(int(cancel),),6)
        if d[3] not in (*range(10),255) or d[7] not in (*range(10),255) or not 0<=d[4]<=d[5]<=180:raise ProtocolError('Invalid Macro status')
        return d[3],d[4],d[5],d[7]
    def macro_txn(self,i,op,*args):return self.macro_request(0xA4,(i,op,*args),4,(op,),timeout=12000 if op==1 else 5000)
    def macro_field(self,i,step,field,*data):return self.macro_request(0xA2,(i,step,field,*data),5,(step,field))
    def macro_mutate(self,i,expected,fn):
        self.require_macro();n=self.nv();self.emit('nv',n)
        if not n['ready'] or n['blocked'] or n['error']:raise ProtocolError('Storage unavailable for Macro edit')
        self.macro_txn(i,0)
        try:
            fn();self.macro_txn(i,1)
        except Exception:
            try:self.macro_txn(i,2)
            except Exception:pass
            raise
        actual=self.macro_read(i)
        if actual!=list(expected):raise ProtocolError('Macro committed but readback mismatch; read actual device values')
        self.emit('nv',self.nv());return actual
    def macro_write(self,i,steps):
        steps=list(steps)
        if len(steps)>180 or not all(map(macro_valid,steps)):raise ProtocolError('Invalid Macro data')
        def apply():
            self.macro_field(i,0,4,len(steps))
            for start in range(0,len(steps),4):
                part=steps[start:start+4];self.macro_txn(i,3,start,len(part),*b''.join(map(macro_bytes,part)))
                self.emit('progress',(start+len(part),len(steps),f'Writing Macro {i+1}'))
        return self.macro_mutate(i,steps,apply)
    def macro_set_count(self,i,count):
        if not 0<=count<=180:raise ProtocolError('Count must be 0..180')
        old=self.macro_read(i);expected=old[:count]+[MACRO_EMPTY]*max(0,count-len(old))
        return self.macro_mutate(i,expected,lambda:self.macro_field(i,0,4,count))
    def macro_write_step(self,i,index,step,clear=False):
        if not 0<=index<180 or not macro_valid(step):raise ProtocolError('Invalid step')
        old=self.macro_read(i)
        if clear and index>=len(old):raise ProtocolError('Step is outside saved Macro count')
        count=max(len(old),index+1);expected=old+[MACRO_EMPTY]*(count-len(old));expected[index]=step
        def apply():
            if count!=len(old):self.macro_field(i,0,4,count)
            if clear:self.macro_field(i,index,5,0)
            else:
                t,d,a,k=step
                self.macro_field(i,index,1,t);self.macro_field(i,index,2,d&255,d>>8)
                self.macro_field(i,index,3,a);self.macro_field(i,index,0,k&255,k>>8)
        return self.macro_mutate(i,expected,apply)
    def macro_delete(self,i):
        self.require_macro();n=self.nv()
        if not n['ready'] or n['blocked'] or n['error']:raise ProtocolError('Storage unavailable')
        d=self.macro_request(0xA3,(i,),4,timeout=12000)
        if d[3] or self.macro_info(i):raise ProtocolError('Macro deletion not verified')
        self.emit('nv',self.nv());return []
    def factory(self):
        # Read-only preflight with distinct FP reply; never reset if it fails.
        if self.factory_probe_supported:
            try:
                d=self.rpc(3,(78,86,0),timeout=5000)
                if len(d)!=32 or d[:3]!=b'FP\x01':
                    raise ProtocolError('Invalid factory preflight reply')
                probe=decode_nv(b'NV'+d[2:])
            except (TransportError,ProtocolError) as e:
                raise TransportError('Factory preflight failed; reset was NOT sent. Reconnect and capture RTT [FACTORY_STAT]/[FACTORY_TX]. '+str(e)) from e
            if probe['result']==-16:
                if d[20:23]==b'FG\x01':
                    mask=d[23]
                    causes=[name for bit,name in ((1,'DFU locked'),(2,'RGB paused'),(4,'BLE settings unavailable'),(8,'Keyboard not idle')) if mask&bit]
                    ble_rc=int.from_bytes(d[24:28],'little',signed=True)
                    raise ProtocolError('Factory reset blocked: '+(', '.join(causes) or 'unknown gate')+f' (BLE rc={ble_rc}). Reset was NOT sent.')
                raise ProtocolError('Factory reset busy: release all keys, exit DFU / RGB pause, then retry in USB mode. Reset was NOT sent.')
            if probe['result'] or not probe['ready'] or probe['blocked']:
                raise ProtocolError(f'Factory preflight rejected (operation={probe["result"]}, storage={probe["error"]}). Reset was NOT sent.')
        # One destructive request only. A timeout is ambiguous: do not resend.
        try:n=decode_nv(self.rpc(3,(78,86,1),timeout=30000))
        except TransportError as e:
            if getattr(self.t,'bluetooth',False):raise TransportError('BLE reset may have cleared the active bond. Switch to USB and inspect bond status/settings before re-pairing; do NOT retry reset automatically.') from e
            raise TransportError('Factory reset outcome unknown. Reconnect and read actual settings before retrying. '+str(e)) from e
        self.emit('nv',n)
        if n['result']==-16:
            raise ProtocolError('Factory reset busy: release all keys, exit DFU / RGB pause, then retry in USB mode.')
        if n['result'] or n['error'] or not n['ready'] or n['dirty'] or n['blocked'] or n['active']!=1 or n['saved']!=1:
            raise ProtocolError(f'Factory reset not verified (operation={n["result"]}, storage={n["error"]}). Release all keys.')
        if getattr(self,'ble_config_supported',False):
            b=self.rpc(4)
            if b[:4]!=b'BND\x01' or any(b[4:8]) or int.from_bytes(b[12:16],'little',signed=True)!=0 or int.from_bytes(b[16:20],'little',signed=True)!=0:
                raise ProtocolError('Factory reset BT bond readback not verified')
        p=self.profile()
        if p['profile']!=1 or p['forced']!=AUTO or p['layer']!=0:raise ProtocolError('Factory reset active state not verified')
        if self.nkro_supported:
            d=self.nkro_status()
            if not d['enabled'] or not d['saved'] or d['pending'] or d['rc']:raise ProtocolError('Factory reset NKRO readback mismatch')
        self.emit('reset_verified',p)
        # Read all nine actual maps, not hardcoded factory values.
        all_maps={}
        for p in range(1,4):
            for l in range(3):all_maps.update(self.load(p,l))
        if self.caps.get('socd'):
            groups=self.socd_read_all()
            if any(cfg!=SOCD_EMPTY for cfg,flags in groups.values()):raise ProtocolError('Factory reset SOCD readback mismatch')
        if self.caps.get('macro'):
            if any(self.macro_info(i) for i in range(10)):raise ProtocolError('Factory reset Macro readback mismatch')
            self.emit('macro_reset',None)
        if n.get('modtap'):
            self.mt_supported=True
            if any(e!=MT_EMPTY for e in self.mt_read_all().values()):raise ProtocolError('Factory reset Mod Tap readback mismatch')
        if n.get('toggle'):
            self.tg_supported=True
            if any(e!=(TG_EMPTY,False) for e in self.tg_read_all().values()):raise ProtocolError('Factory reset Toggle readback mismatch')
        if self.dual_supported:
            self.profile()
            rgb=self.fx_lighting(refresh=True);keys=self.fx_keypress();power=self.fx_power()
            if not rgb['enabled'] or rgb['args']!=fx_args(4,7,80,(255,0,0),8000,1,30) or keys['args']!=KEYPRESS_DEFAULT or (power['reverse'],power['timeout'],power['pct'],power['down'],power['up'])!=(0,60,15,1000,300):
                raise ProtocolError('Factory reset RGB settings readback mismatch')
            for pixel in sorted(FX_PIXEL_SET):
                entry=pixel_decode(self.rpc(0xEE,pixel),pixel)
                if entry['rc'] or entry['rgb']!=(0,0,0) or entry['binding']!=0:raise ProtocolError(f'Factory reset custom RGB/binding mismatch {pixel}')
        self.emit('factory_done',len(all_maps))
    def fx_cmd(self,cmd,args=(),check=True):
        if not self.fx_supported:raise ProtocolError('RGB effects require firmware v0.2.5.22 or later.')
        d=fx_decode(self.rpc(cmd,args,timeout=3000),cmd);self.emit('fx_status',d)
        if check and d['rc']:raise ProtocolError(f'RGB effect request refused rc={d["rc"]}; stop diagnostics, release keys and inspect status.')
        return d
    def fx_set(self,args):
        mode,scope,pct,r,g,b,lo,hi,fast,fps=args
        args=fx_args(mode,scope,pct,(r,g,b),lo|(hi<<8),fast,fps)
        if not mode and not self.independent_supported:return self.rgb_run(0xE3)
        d=self.fx_cmd(0xE6,args)
        if (d['mode'],d['scope'],d['pct'],*d['rgb'],d['period']&255,d['period']>>8,d['fast'],d['fps'])!=args:
            raise ProtocolError('FX configuration acknowledgement mismatch.')
        # Async worker; status is polled, not described as optical verification.
        return d
    def fx_power(self,args=None,refresh=False,publish=True):
        if not self.power_supported:raise ProtocolError('RGB standby requires v0.2.5.26 or newer.')
        cmd=0xEA if args is None else 0xEB
        d=power_decode(self.rpc(cmd,() if args is None else args),cmd)
        d['reload']=refresh and not d['rc']
        if publish:self.emit('fx_power',d)
        if d['rc']:raise ProtocolError(f'RGB power request refused rc={d["rc"]}; release keys and check storage.')
        return d
    def fx_keypress(self,args=None,refresh=False,publish=True):
        if not self.dual_supported:raise ProtocolError('Keypress Light requires v0.2.5.27 or later')
        d=keypress_decode(self.rpc(0xEC,(0,) if args is None else (1,*args)));d['reload']=refresh or args is not None
        if publish:self.emit('fx_keypress',d)
        if d['rc']:raise ProtocolError(f'Keypress request refused rc={d["rc"]}')
        if args is not None and tuple(args)!=d['args']:raise ProtocolError('Keypress readback mismatch')
        return d
    def lock_colors(self,profile,colors=None):
        if profile not in (1,2,3):raise ProtocolError('Invalid Lock LED profile')
        if colors is not None and (len(colors)!=3 or any(c not in range(5) for c in colors)):
            raise ProtocolError('Invalid Lock LED colors')
        d=self.rpc(0xF0,(int(colors is not None),profile,*(colors or ())),timeout=30000)
        if d[:4]!=b'LK\x01\xF0' or d[4]!=profile or d[9]!=100:
            raise ProtocolError('Invalid Lock LED response')
        rc=struct.unpack_from('<i',d,16)[0]
        if rc:raise ProtocolError(f'Lock LED save error {rc}; release keys and check DFU/storage')
        result=tuple(d[5:8])
        if any(c not in range(5) for c in result) or (colors is not None and result!=tuple(colors)):
            raise ProtocolError('Lock LED readback mismatch')
        self.emit('lock_colors',(profile,result,d[8]&7,d[10]))
        return result
    def fx_lighting(self,op=0,refresh=False):
        if not self.dual_supported:raise ProtocolError('RGB Save All requires v0.2.5.27 or later')
        d=lighting_decode(self.rpc(0xED,(op,),timeout=30000))
        if d['rc']:raise ProtocolError(f'RGB settings rc={d["rc"]}; profile may have changed; saved mask {d["saved_mask"]:03b}. Refresh, release keys, check storage/DFU.')
        if op in (1,2) and not d['saved'] or op==3 and (d['saved_mask']!=7 or not d['shared_saved']):raise ProtocolError('RGB save not verified')
        if self.profile_supported:
            # Coherent readback: the device revision changes on Profile switch/reset.
            # Discard mixed snapshots and retry; no write is repeated.
            for _ in range(3):
                token=(d['profile'],d['revision']);reload=refresh or op==2 or token!=self.rgb_revision
                power=self.fx_power(refresh=reload,publish=False);keys=self.fx_keypress(refresh=reload,publish=False)
                end=lighting_decode(self.rpc(0xED,(0,)))
                if token==(end['profile'],end['revision']):
                    active=None
                    if self.caps.get('profile')!=end['profile']:
                        active=self.profile()
                        if active['profile']!=end['profile']:
                            d=lighting_decode(self.rpc(0xED,(0,)));continue
                    self.rgb_revision=token;d=end;d['reload']=reload
                    self.emit('fx_power',power);self.emit('fx_keypress',keys);self.emit('fx_lighting',d)
                    if active is not None:self.emit('active',active)
                    return d
                d=end
            # Rapid physical cycling: next poll will retry; don't publish mixed state.
            if op or refresh:raise ProtocolError('RGB profile is changing; Get Settings again.')
            return d
        d['reload']=refresh or op==2;self.emit('fx_lighting',d)
        if refresh or op==2:self.fx_power(refresh=True);self.fx_keypress(refresh=True)
        return d
    def apply_profile_rgb(self,kind,args,timeout=22):
        """User Apply only: write RAM then explicitly persist the same Profile.
        Keep fx_set/fx_keypress low-level for DFU, diagnostics and older FW.
        Never replay an ambiguous timed-out write. Retry only explicit BUSY.
        """
        if kind not in ('fx_set','fx_keypress'):raise ValueError('Invalid RGB Apply operation')
        apply=self.fx_set if kind=='fx_set' else self.fx_keypress
        if not self.profile_supported:return apply(args)
        previous=self.edit_profile
        expected=previous or self.caps.get('profile')
        def read_lighting():
            d=lighting_decode(self.rpc(0xED,(0,)))
            if d['rc'] or d['profile']!=expected:raise ProtocolError('RGB Profile changed; refresh before editing or saving.')
            return d
        before=read_lighting();token=(before['profile'],before['revision'])
        self.edit_profile=expected
        try:
            result=apply(args)
            def verify_applied():
                d=read_lighting()
                if (d['profile'],d['revision'])!=token:raise ProtocolError('RGB Profile switched or reset during Apply; no further write.')
                if kind=='fx_set':
                    if not d['enabled'] or d['args']!=tuple(args):raise ProtocolError('General Effect RAM readback mismatch.')
                else:
                    k=keypress_decode(self.rpc(0xEC,(0,)))
                    if k['rc'] or k['args']!=tuple(args):raise ProtocolError('Keypress Light RAM readback mismatch.')
                return d
            try:
                end=time.monotonic()+timeout
                self.emit('rgb_apply_status',f'P{expected}: applied to RAM; waiting for durable save. Release all keys / Toggle latches.')
                while True:
                    d=verify_applied()
                    if d['saved'] and d['shared_saved']:break
                    n=self.nv();self.emit('nv',n)
                    if n['active']!=expected:raise ProtocolError('Active Profile changed; no save sent.')
                    if not n['ready'] or n['blocked'] or n['result'] or n['error']:raise ProtocolError('Storage unavailable / blocked / error.')
                    if not n['dirty']:
                        # ED1 is synchronous and verifies the ZMS record on the device.
                        # Only a returned -EBUSY is safe to retry, not a timeout.
                        a=lighting_decode(self.rpc(0xED,(1,),timeout=30000))
                        if a['profile']!=expected or a['revision']!=token[1]:raise ProtocolError('Profile changed during Save; inspect saved mask.')
                        if not a['rc']:
                            if not a['saved'] or not a['shared_saved']:raise ProtocolError('Device did not verify RGB save.')
                            break
                        if a['rc']!=-16:raise ProtocolError(f'RGB save refused rc={a["rc"]}; saved mask {a["saved_mask"]:03b}.')
                        ddf=self.dfu_info()
                        if not ddf['confirmed'] or ddf['state'] or ddf['manifest'] or ddf['reboot'] or ddf['swap']!=1:raise ProtocolError('DFU lock; RGB settings cannot be saved.')
                    if time.monotonic()>=end:raise ProtocolError('Storage / keyboard still busy; release keys and Toggle latches, then Save Profile.')
                    time.sleep(.15);self.pump()
                d=verify_applied()
                if not d['saved'] or not d['shared_saved']:raise ProtocolError('Save readback not verified.')
                d=self.fx_lighting(0)
                if (d['profile'],d['revision'])!=token or not d['saved'] or not d['shared_saved']:raise ProtocolError('Profile changed before final readback.')
            except TransportError as e:
                raise TransportError(f'P{expected}: Apply acknowledged; persistence not verified. {e}') from e
            except ProtocolError as e:
                raise ProtocolError(f'P{expected}: Apply acknowledged; persistence not verified. {e}') from e
            self.emit('rgb_apply_status',f'P{expected}: Applied and SAVED / verified.')
            return result
        finally:self.edit_profile=previous
    def fx_pixel_read(self,pixel):
        d=pixel_decode(self.rpc(0xEE,pixel),pixel)
        if d['rc']:raise ProtocolError(f'RGB pixel read rc={d["rc"]}')
        self.emit('fx_pixel_read',d);return d
    def fx_pixel(self,pixel,color):return self.fx_cmd(0xE8,fx_pixel_args(pixel,color))
    def fx_bind(self,pixel,pos,xy):return self.fx_cmd(0xE9,fx_bind_args(pixel,pos,xy))
    def rgb_cmd(self,cmd,args=()):
        if not self.rgb_supported:raise ProtocolError('RGB needs RG01-capable firmware.')
        if cmd==0xE4 and not self.rgb_static_supported:raise ProtocolError('Static RGB needs RS01-capable firmware (v0.2.5.20 or later).')
        if cmd==0xE5 and not self.rgb_cmd(0xE0)['multi']:raise ProtocolError('Multi LED requires Static RGB Fix capability.')
        d=rgb_decode(self.rpc(cmd,args,timeout=3000),cmd);self.emit('rgb_status',d)
        if d['rc']:raise ProtocolError(f'RGB request refused rc={d["rc"]}; release keys and inspect device status.')
        return d
    def rgb_run(self,cmd,args=(),cancel=None):
        if cancel is not None and cancel.is_set():return self.rgb_cmd(0xE3)
        d=self.rgb_cmd(cmd,args);end=time.monotonic()+(30 if cmd in (0xE4,0xE5) else 6)
        while d['busy']:
            if cancel is not None and cancel.is_set():return self.rgb_cmd(0xE3)
            if time.monotonic()>=end:
                self.rgb_cmd(0xE3)
                raise ProtocolError('RGB job timed out; Off requested.')
            time.sleep(.10);d=self.rgb_cmd(0xE0)
        if cancel is not None and cancel.is_set():return self.rgb_cmd(0xE3)
        if d['error'] or d['state']==5:raise ProtocolError(f'RGB job failed: rc={d["error"]}; ACK mask 0x{d["ack"]:02X}. Inspect LED power, SDB and I2C.')
        if cmd==0xE1 and (d['state']!=0 or not d['dark'] or d['ack'] not in (7,11)):raise ProtocolError('RGB probe result not verified')
        if cmd==0xE2 and (not d['lit'] or d['mode'] or (d['chip'],d['sw'],d['group'],*d['rgb'])!=tuple(args)):raise ProtocolError('RGB pixel state not verified')
        if cmd==0xE4 and (not d['lit'] or d['mode']!=1 or (d['scope'],*d['rgb'],d['brightness'])!=tuple(args) or d['count']!=rgb_scope_count(args[0]) or d['media']!=0x6f):raise ProtocolError('Static frame readback mismatch; request Off')
        if cmd==0xE5 and (not d['lit'] or d['mode']!=2 or (d['chip'],d['count'],*d['rgb'])!=tuple(args) or d['media']!=0x6f):raise ProtocolError('Multi LED readback mismatch; request Off')
        if cmd==0xE3 and (not d['dark'] or d['busy'] or d['lit']):
            if getattr(self,'lock_supported',False):
                lock=self.rpc(0xF0,(0,self.caps.get('profile',1)))
                if lock[:4]==b'LK\x01\xF0' and lock[8]&7 and not lighting_decode(self.rpc(0xED,(0,)))['enabled']:
                    self.emit('debug','[HOST] General RGB Off verified; PC Lock LEDs remain at 100%.')
                    return d
            raise ProtocolError('RGB Off not verified')
        return d
    def rgb_static(self,args,cancel,cmd=0xE4):
        try:
            self.rgb_run(cmd,args,cancel)
        except Exception:
            try:self.rgb_run(0xE3)
            except Exception as off_error:self.emit('debug','[HOST] RGB Off failed: '+str(off_error))
            raise
    def rgb_scan(self,scope,color,three,dwell,cancel):
        if not 1<=scope<=7 or not 200<=dwell<=2000 or not any(color) or len(color)!=3 or any(not 0<=v<=255 for v in color):raise ValueError('Scan settings invalid.')
        coords=[(c,sw,g,label) for c,sw,g,label in RGB_SCAN if scope&(1<<c)]
        colors=((255,0,0),(0,255,0),(0,0,255)) if three else (tuple(color),)
        total=len(coords)*len(colors);done=0
        try:
            for chip,sw,g,label in coords:
                for rgb in colors:
                    if cancel.is_set():return
                    d=self.rgb_run(0xE2,(chip,sw,g,*rgb),cancel)
                    if cancel.is_set() or not d['lit']:return
                    done+=1
                    self.emit('rgb_scan_progress',(done,total,RGB_CHIPS[chip].split()[0]+' '+label,rgb))
                    until=time.monotonic()+dwell/1000
                    while time.monotonic()<until:
                        if cancel.wait(min(.05,max(0,until-time.monotonic()))):return
                        self.pump()
        finally:
            self.rgb_run(0xE3)
            self.emit('rgb_scan_result',(done,total,cancel.is_set()))
    def dfu_cmd(self,cmd,args=(),timeout=5000):
        d=dfu_decode(self.rpc(cmd,args,timeout=timeout),cmd);self.dfu=d
        # Avoid flooding the Tk queue with one event per 16-byte write.
        if cmd!=0xD3 or d['rc']:self.emit('dfu_status',d)
        if cmd!=0xD0 and d['rc']:raise ProtocolError(f'DFU {cmd:02X} refused: rc={d["rc"]}. Read Status; do not retry a timed-out command blindly.')
        return d
    def dfu_info(self):return self.dfu_cmd(0xD0)
    def dfu_pause_cmd(self,op):
        d=self.rpc(0xEF,(op,))
        if len(d)!=32 or d[:4]!=b'RP\x01\xef' or d[4]>1 or d[5]>1:raise ProtocolError('Invalid RGB pause reply')
        rc=struct.unpack_from('<i',d,16)[0]
        if rc:raise ProtocolError(f'RGB pause refused rc={rc}')
        return bool(d[4]),bool(d[5])
    def dfu_prepare(self):
        d=self.dfu_info()
        if d['rc'] or not d['ready'] or not d['confirmed'] or d['state'] or d['swap']!=1 or d['manifest'] or d['reboot'] or not self.rgb_supported:return d
        self.emit('dfu_message','Stopping RGB temporarily for DFU; no settings are saved ...')
        if self.independent_supported:
            self.dfu_native_pause=True
            if not self.dfu_pause_cmd(1)[0]:raise ProtocolError('RGB pause not acknowledged')
        else:
            rg=self.rgb_cmd(0xE0)
            if rg['mode']==3 and self.fx_supported and self.dfu_rgb_snapshot is None:
                f=self.fx_cmd(0xE7)
                if f['state'] in (1,2) and f['mode']:
                    self.dfu_rgb_snapshot=fx_args(f['mode'],f['scope'],f['pct'],f['rgb'],f['period'],f['fast'],f['fps'],f['cap'])
            if not rg['dark'] or rg['busy'] or rg['lit']:self.rgb_run(0xE3)
        end=time.monotonic()+6
        while True:
            rg=self.rgb_cmd(0xE0)
            if rg['dark'] and not rg['busy'] and not rg['lit']:break
            if time.monotonic()>=end:raise ProtocolError('RGB did not stop safely; do not upload')
            time.sleep(.05)
        d=self.dfu_info()
        self.emit('dfu_message','RGB stopped; update ready.' if d['idle'] and d['storage'] else 'RGB stopped. Release all keys / Toggle latches; click Get Status.')
        return d
    def dfu_restore(self):
        if not self.dfu_native_pause and self.dfu_rgb_snapshot is None:return self.dfu_info()
        d=self.dfu_info()
        if not d['confirmed'] or d['state'] or d['swap']!=1 or d['manifest'] or d['reboot']:return d
        if self.dfu_native_pause:
            if self.dfu_pause_cmd(2)[0]:raise ProtocolError('RGB resume not acknowledged')
            self.dfu_native_pause=False
        elif self.dfu_rgb_snapshot is not None:
            end=time.monotonic()+4
            while not d['idle'] and time.monotonic()<end:
                time.sleep(.1);d=self.dfu_info()
            if not d['idle']:raise ProtocolError('Release all keys before restoring RGB; click Get Status then close updater again')
            self.fx_set(self.dfu_rgb_snapshot);self.dfu_rgb_snapshot=None
        self.emit('dfu_message','Previous RGB operation restored; click Get Status to prepare another upload.')
        return self.dfu_info()
    def dfu_abort(self):
        d=self.dfu_cmd(0xD6)
        if d['state']!=0 or d['manifest']:raise ProtocolError('Abort not verified; inspect boot state')
        self.dfu_restore();return d
    def dfu_upload(self,blob,cancel):
        pkg=dfu_package(blob)
        if getattr(self.t,'bluetooth',False) and pkg['release']<0x00030027:
            raise ProtocolError('BLE DFU requires target FW v0.3.0.39 or later; use USB for legacy firmware.')
        d=self.dfu_prepare()
        reason=dfu_update_error(pkg,d)
        if reason:raise ProtocolError(reason)
        def cancelled():
            if cancel.is_set():
                self.dfu_abort();self.emit('dfu_message','Upload aborted before boot marking; current firmware unchanged.');return True
            return False
        for offset in range(0,116,28):
            if cancelled():return
            part=pkg['manifest'][offset:offset+28]
            a=self.dfu_cmd(0xD1,(offset,len(part),*part))
            if a['manifest']!=offset+len(part):raise ProtocolError('Manifest offset mismatch')
        if cancelled():return
        self.emit('dfu_message','Authenticating manifest and clearing only inactive image slot ...')
        a=self.dfu_cmd(0xD2,timeout=120000)
        if a['state']!=1 or a['written'] or a['size']!=pkg['size']:raise ProtocolError('Unexpected DFU begin state')
        image=pkg['image'];n=len(image)
        chunk=self.t.dfu_chunk() if getattr(self.t,'bluetooth',False) else 16
        for offset in range(0,n,chunk):
            if cancelled():return
            part=image[offset:offset+chunk]
            a=self.dfu_cmd(0xD3,(*offset.to_bytes(4,'little'),len(part),*part))
            if a['state']!=1 or a['written']!=offset+len(part):raise ProtocolError('Durable write offset mismatch')
            if offset//512!=(offset+len(part))//512 or offset+len(part)==n:self.emit('dfu_progress',(offset+len(part),n))
        if cancelled():return
        self.emit('dfu_message','Device verifying staged image signature manifest and SHA-256 ...')
        a=self.dfu_cmd(0xD4,timeout=120000)
        if a['state']!=3 or a['written']!=n:raise ProtocolError('Staged image not verified')
        if cancelled():return
        d=self.dfu_info()
        if d['state']!=3 or d['written']!=n or d['size']!=n:
            raise ProtocolError('Verified session no longer active. Current image unchanged; inspect Status / RTT before a new upload.')
        self.emit('dfu_message','Staged and verified. Current image still running. Select Mark test boot, then Reboot.' if not d['rc'] else 'Image verified; waiting for fresh power / link eligibility. Keep this BT slot connected.')
    def dfu_test(self):
        d=self.dfu_info()
        if d['state']!=3 or d['rc'] or not d['ready'] or not d['confirmed'] or not d['idle'] or not d['storage'] or d['swap']!=1:
            raise ProtocolError('Mark not sent: staged image or safety eligibility changed. Inspect Status.')
        a=self.dfu_cmd(0xD5,timeout=30000)
        if a['state']!=5 or a['swap']!=2:raise ProtocolError('Test boot mark not verified; inspect Status, do not erase')
        self.emit('dfu_message','Trial boot pending. Reboot to run new image; no permanent confirmation yet.')
    def dfu_confirm(self):
        a=self.dfu_cmd(0xD7,timeout=30000)
        if not a['confirmed'] or a['swap']!=1:raise ProtocolError('Confirmation not verified')
        self.dfu_native_pause=False;self.dfu_rgb_snapshot=None
        self.emit('dfu_message','Running diagnostic image confirmed.' if self.diagnostic else 'Running image confirmed. Settings writes enabled; saved RGB starts automatically.')
    def dfu_reboot(self):
        a=self.dfu_cmd(0xD8)
        if not a['reboot']:raise ProtocolError('Reboot not acknowledged')
        self.dfu_native_pause=False;self.dfu_rgb_snapshot=None
        self.emit('dfu_message','Reboot acknowledged. Reconnect and inspect running version / trial status.')
    def close(self): self.closed=True;self.t.close()


class Worker(threading.Thread):
    def __init__(self,events,demo=False):
        super().__init__(daemon=True);self.events=events;self.jobs=queue.Queue();self.demo=demo;self.client=None;self.stop_flag=False
    def emit(self,*a):self.events.put(a)
    def run(self):
        next_snap=next_status=next_socd=next_macro=next_tg=next_rgb=next_power=0;watch=None;macro_watch=False;tg_watch=None;rgb_watch=False;power_watch=False; power_interval=1; battery_tab=False; next_soc=0; soc=None; next_quiet_events=0
        while not self.stop_flag:
            try: task,args=self.jobs.get(timeout=.025)
            except queue.Empty:
                if self.client:
                    try:
                        now=time.monotonic()
                        if self.client.dfu and self.client.dfu['state']!=0:
                            # No competing profile/recorder requests while a staged transaction
                            # owns the device. D0 is read-only and never extends its deadline.
                            if now>=next_status:
                                next_status=now+1
                                self.client.dfu_info()
                            continue
                        quiet_ble=power_watch and battery_tab and getattr(self.client.t,'bluetooth',False)
                        if not quiet_ble or now>=next_quiet_events:
                            self.client.pump()
                            next_quiet_events=time.monotonic()+2
                        if power_watch and self.client.power_telemetry_supported and now>=next_power:
                            next_power=now+max(.5,power_interval-.25)
                            sample=self.client.power_telemetry()
                            if getattr(self.client.t,'bluetooth',False) and now>=next_soc:
                                soc=self.client.t.battery_level()
                                next_soc=time.monotonic()+15
                            if sample is not None:
                                sample['soc']=soc if getattr(self.client.t,'bluetooth',False) else None
                                self.emit('power_telemetry',sample)
                        if quiet_ble:continue
                        if self.client.caps.get('snapshot') and not self.demo and now>=next_snap:
                            self.emit('snapshot',decode_snapshot(self.client.rpc(0x6B)));next_snap=now+.12
                        if watch is not None and self.client.caps.get('socd') and now>=next_socd:
                            cfg,flags=self.client.socd_get(watch);self.emit('socd_live',(watch,cfg,flags));next_socd=now+.25
                        if macro_watch and self.client.caps.get('macro') and now>=next_macro:
                            self.emit('macro_live',self.client.macro_status());next_macro=now+.5
                        if tg_watch is not None and self.client.tg_supported and now>=next_tg:
                            self.client.tg_info();self.emit('tg_live_slot',(tg_watch,self.client.tg_get(tg_watch)));next_tg=now+.5
                        if rgb_watch and self.client.rgb_supported and now>=next_rgb:
                            self.client.rgb_cmd(0xE0)
                            if self.client.fx_supported:self.client.fx_cmd(0xE7,check=False)
                            if self.client.profile_supported:self.client.fx_lighting()
                            else:
                                if self.client.power_supported:self.client.fx_power()
                                if self.client.dual_supported:self.client.fx_keypress();self.client.fx_lighting()
                            next_rgb=now+.5
                        if now>=next_status:
                            next_status=now+2
                            if not self.client.diagnostic:
                                self.emit('active',self.client.profile());self.emit('nv',self.client.nv())
                            if self.client.dfu is not None:self.client.dfu_info()
                            if self.client.nkro_supported:self.client.nkro_status()
                    except Exception as e:self.fail(e,True)
                continue
            if task=='rf_handoff':
                ready,errors,abandoned=args
                try:
                    if abandoned.is_set():raise ProtocolError('RF handoff cancelled')
                    if self.client and self.client.dfu and self.client.dfu['state']!=0:
                        raise ProtocolError('Finish DFU before RF test')
                    if self.client:
                        self.client.close();self.client=None
                        self.emit('disconnected','RF test owns USB control; reconnect after test')
                    watch=None;macro_watch=False;tg_watch=None;rgb_watch=False;power_watch=False
                except Exception as ex:errors.append(str(ex))
                finally:ready.set()
                continue
            if task=='quit': self.stop_flag=True;break
            if task=='socd_unwatch':watch=None;continue
            if task=='macro_unwatch':macro_watch=False;continue
            if task=='tg_unwatch':tg_watch=None;continue
            if task=='tg_watch':tg_watch=args[0];continue
            if task=='rgb_watch':rgb_watch=bool(args[0]);continue
            if task=='power_watch':power_watch=bool(args[0]);power_interval=int(args[1]) if len(args)>1 else 1;next_power=0;next_soc=0;soc=None;continue
            if task=='battery_tab':battery_tab=bool(args[0]);continue
            expected=None
            if task.startswith('profile_rgb:'):
                task=task.split(':',1)[1];expected,args=args[0],args[1:]
            try:
                if self.client:self.client.edit_profile=expected
                if task=='connect':
                    next_power=next_soc=0;soc=None
                    watch=None;macro_watch=False;tg_watch=None;rgb_watch=False
                    if self.client:self.client.close()
                    mode=args[1] if len(args)>1 else 'USB'
                    if self.demo:transport=DemoTransport()
                    elif mode=='USB':transport=HidTransport()
                    else:
                        from ble_config_transport_v044 import BleConfigTransport
                        transport=BleConfigTransport(int(mode[-1]),TransportError)
                    if self.demo:
                        transport.dfu_release=NKRO_RELEASE
                        transport.lighting_defaults();transport.lighting_saved=None;transport.profile_init()
                    self.client=Client(transport,self.emit,target=args[0] if args and not self.demo else 'Auto')
                    p=self.client.connect()
                    self.emit('bt_host_supported',self.client.bt_host_supported)
                    if self.client.bt_host_supported:
                        try:self.client.bt_hosts(auto=True)
                        except ProtocolError as e:self.emit('bt_host_error',str(e))
                    if p is not None:
                        self.client.load(p['profile'],p['layer']);self.emit('view',(p['profile'],p['layer']))
                    if self.client.mt_supported:self.client.mt_read_all()
                    if self.client.tg_supported:self.client.tg_read_all()
                elif task=='disconnect':
                    watch=None;macro_watch=False;tg_watch=None;rgb_watch=False
                    if self.client:
                        if self.client.rgb_supported:
                            try:
                                # v27 settings distinguish explicit Off from closing a tool.
                                # Leave continuous FX running; stop legacy diagnostics only.
                                d=self.client.rgb_cmd(0xE0)
                                if self.client.dfu_native_pause or self.client.dfu_rgb_snapshot is not None:self.client.dfu_restore()
                                elif d['mode']!=3 and (d['busy'] or d['lit']):self.client.rgb_run(0xE3)
                            except Exception:pass # physical USB link loss still shuts down FX
                        self.client.close();self.client=None
                    self.emit('disconnected','Disconnected')
                elif not self.client:raise ProtocolError('Connect the keyboard first')
                elif self.client.diagnostic and not task.startswith('dfu_'):
                    raise ProtocolError('Only USB DFU and Debug are available on this diagnostic firmware')
                elif task=='switch':
                    p=self.client.switch(*args);self.client.load(p['profile'],p['layer']);self.emit('view',(p['profile'],p['layer']))
                    if rgb_watch and self.client.profile_supported:self.client.fx_lighting()
                elif task=='refresh':
                    p=self.client.profile();self.emit('active',p);self.emit('nv',self.client.nv());self.client.load(p['profile'],p['layer']);self.emit('view',(p['profile'],p['layer']))
                elif task=='read_all':
                    for p in range(1,4):
                        for l in range(3):self.client.load(p,l)
                elif task=='write':self.client.write_all(*args)
                elif task=='bt_hosts':self.client.bt_hosts(auto=True)
                elif task=='bt_host_set':
                    self.client.bt_host_set(*args);self.client.bt_hosts()
                elif task=='reset':
                    self.client.factory()
                    if self.client.bt_host_supported:self.client.bt_hosts()
                elif task=='storage':
                    self.emit('nv',self.client.nv())
                    if self.client.nkro_supported:self.client.nkro_status()
                elif task=='nkro_set':self.client.nkro_set(*args)
                elif task=='rgb_info':
                    self.client.rgb_cmd(0xE0)
                    if self.client.fx_supported:self.client.fx_cmd(0xE7,check=False)
                    if self.client.profile_supported:self.client.fx_lighting(refresh=True)
                    else:
                        if self.client.power_supported:self.client.fx_power()
                        if self.client.dual_supported:self.client.fx_keypress(refresh=True);self.client.fx_lighting(refresh=True)
                elif task=='fx_keypress':
                    if args:self.client.apply_profile_rgb(task,args[0])
                    else:self.client.fx_keypress()
                elif task=='lock_colors':self.client.lock_colors(*args)
                elif task=='fx_lighting':self.client.fx_lighting(*args,refresh=True)
                elif task=='fx_pixel_read':self.client.fx_pixel_read(*args)
                elif task=='fx_power':self.client.fx_power(*args,refresh=not args)
                elif task=='fx_set':self.client.apply_profile_rgb(task,args[0])
                elif task=='fx_pixel':self.client.fx_pixel(*args)
                elif task=='fx_bind':self.client.fx_bind(*args)
                elif task=='fx_info':self.client.fx_cmd(0xE7,check=False)
                elif task=='rgb_probe':self.client.rgb_run(0xE1)
                elif task=='rgb_pixel':self.client.rgb_run(0xE2,args)
                elif task=='rgb_off':self.client.rgb_run(0xE3)
                elif task=='rgb_static':self.client.rgb_static(*args)
                elif task=='rgb_multi':self.client.rgb_static(*args,cmd=0xE5)
                elif task=='rgb_scan':self.client.rgb_scan(*args)
                elif task=='dfu_info':self.client.dfu_prepare()
                elif task=='dfu_restore':self.client.dfu_restore()
                elif task=='dfu_upload':self.client.dfu_upload(*args)
                elif task=='dfu_abort':self.client.dfu_abort();self.emit('dfu_message','Aborted. No boot mark; current image unchanged.')
                elif task=='dfu_test':self.client.dfu_test()
                elif task=='dfu_confirm':self.client.dfu_confirm()
                elif task=='dfu_reboot':
                    previous=self.client.dfu or {}
                    ble=getattr(self.client.t,'bluetooth',False)
                    serial=getattr(self.client.t,'serial',None) if self.client.wireless else None
                    slot=self.client.t.slot if ble else None
                    self.client.dfu_reboot()
                    if self.demo:
                        self.client.dfu_info();self.emit('dfu_message','DEMO reboot only; no hardware action.')
                    else:
                        if ble:time.sleep(3.2) # Keep GATT alive until the reboot grace period has elapsed.
                        self.client.close();self.client=None;watch=None;macro_watch=False;tg_watch=None
                        self.emit('disconnected','DFU reboot requested. Reconnect to the SAME BT slot (do not re-pair).' if ble else 'DFU reboot requested. Reconnect when USB returns')
                        if serial:
                            # Retry read-only identification/status, never a reboot or confirmation.
                            # Buffer events until the same device reports a changed boot state.
                            self.emit('dfu_message','Waiting for the same Wireless keyboard to reboot ...')
                            self.client=self.reconnect_wireless(serial,previous,slot)
                            if self.client:self.emit('dfu_message','Reconnected. Verify the trial before confirming.')
                            else:self.emit('dfu_message','Automatic reconnect timed out. Reconnect to the same BT slot or USB link manually; do not re-pair.')
                elif task=='socd_get':
                    watch=args[0];cfg,flags=self.client.socd_get(watch);self.emit('socd_group',(watch,cfg,flags))
                elif task=='socd_all':
                    watch=args[0];data=self.client.socd_read_all();self.emit('socd_group',(watch,*data[watch]))
                elif task=='socd_set':
                    watch=args[0];self.client.socd_set(*args);self.emit('socd_result',f'Group {watch} written, read back and SAVED.')
                elif task=='socd_clear':
                    group,watch=args;self.client.socd_clear(group)
                    if group==255:self.emit('socd_group',(watch,*self.client.socd_get(watch)))
                elif task=='mt_all':self.client.mt_read_all()
                elif task=='mt_info':self.client.mt_info()
                elif task=='mt_get':self.emit('mt_slot',(args[0],self.client.mt_get(args[0])))
                elif task=='mt_set':self.client.mt_set(*args)
                elif task=='mt_clear':self.client.mt_clear(*args)
                elif task=='tg_all':self.client.tg_read_all();tg_watch=args[0] if args else None
                elif task=='tg_info':self.client.tg_info();self.emit('tg_live_slot',(args[0],self.client.tg_get(args[0]))) if args else None
                elif task=='tg_get':tg_watch=args[0];self.emit('tg_slot',(args[0],self.client.tg_get(args[0])))
                elif task=='tg_set':self.client.tg_set(*args);tg_watch=args[0]
                elif task=='tg_clear':self.client.tg_clear(*args)
                elif task=='tg_release':self.client.tg_release_all()
                elif task.startswith('macro_'):
                    macro_watch=True;i=args[0] if args else 0
                    if task=='macro_read':steps=self.client.macro_read(i)
                    elif task=='macro_write':steps=self.client.macro_write(*args)
                    elif task=='macro_delete':steps=self.client.macro_delete(i)
                    elif task=='macro_count':self.emit('macro_count',(i,self.client.macro_info(i)));steps=None
                    elif task=='macro_set_count':steps=self.client.macro_set_count(*args)
                    elif task=='macro_load_step':
                        all_steps=self.client.macro_read(i);j=args[1];self.emit('macro_step',(j,all_steps[j] if 0<=j<len(all_steps) else MACRO_EMPTY));steps=None
                    elif task=='macro_write_step':steps=self.client.macro_write_step(*args)
                    elif task=='macro_cancel':self.emit('macro_live',self.client.macro_status(True));steps=None
                    else:raise ProtocolError('Unknown Macro task')
                    if steps is not None:self.emit('macro_data',(i,steps,task!='macro_read'))
                else:raise ProtocolError('Unknown task')
            except Exception as e:self.fail(e,task=='connect' or isinstance(e,TransportError))
            finally:
                if self.client:self.client.edit_profile=None
                self.emit('done',task)
        if self.client:self.client.close()
    def reconnect_wireless(self,serial,previous,slot=None):
        end=time.monotonic()+(35 if slot else 20)
        time.sleep(1)
        while time.monotonic()<end:
            transport=None
            try:
                if slot:
                    from ble_config_transport_v044 import BleConfigTransport
                    transport=BleConfigTransport(slot,TransportError)
                else:transport=HidTransport()
                if transport.serial!=serial:raise TransportError('Keyboard identity mismatch')
                events=[];candidate=Client(transport,lambda *a:events.append(a),target='JP_WIRELESS')
                p=candidate.connect();d=candidate.dfu
                if not d or d['reboot'] or (d['release'],d['confirmed'])==(previous.get('release'),previous.get('confirmed')):
                    raise TransportError('Waiting for changed boot state')
                if p is not None:
                    candidate.load(p['profile'],p['layer']);events.append(('view',(p['profile'],p['layer'])))
                    if candidate.mt_supported:candidate.mt_read_all()
                    if candidate.tg_supported:candidate.tg_read_all()
                events.append(('bt_host_supported',candidate.bt_host_supported))
                candidate.emit=self.emit
                for ev in events:self.emit(*ev)
                return candidate
            except (TransportError,ProtocolError,OSError,ValueError):
                if transport:transport.close()
                time.sleep(.5)
        return None
    def fail(self,e,disconnect):
        self.emit('error',str(e))
        if disconnect:
            if self.client:self.client.close();self.client=None
            self.emit('disconnected','Connection lost / unavailable')


class SOCDPage:
    """The same serialized worker owns the device; no second HID connection."""
    def __init__(self,app):
        self.app=app;self.win=tk.Toplevel(app.root);self.win.title('SOCD Settings - '+VERSION)
        self.win.configure(bg=app.BG);self.win.geometry('940x680');self.win.minsize(780,560)
        self.win.protocol('WM_DELETE_WINDOW',self.close)
        self.group=tk.StringVar(value='0');self.mode=tk.StringVar(value=SOCD_MODES[0]);self.status=tk.StringVar(value='Reading 120 groups ...')
        self.live=tk.StringVar(value='Select and read a group.');self.summary=tk.StringVar(value='Groups not read');self.data={}
        self.controls=[];self.inputs=[]
        root=ttk.Frame(self.win,padding=16);root.pack(fill='both',expand=True)
        ttk.Label(root,text='SOCD SETTINGS',font=('Segoe UI',20,'bold')).pack(anchor='w')
        ttk.Label(root,text='120 groups  |  Physical key arbitration  |  '+('DEMO - no device' if app.demo else 'Firmware controlled'),foreground=app.SUB).pack(anchor='w',pady=(0,8))
        bar=ttk.Frame(root);bar.pack(fill='x',pady=3)
        ttk.Label(bar,text='Group (0-119)').pack(side='left',padx=(0,8));box=ttk.Combobox(bar,textvariable=self.group,values=tuple(map(str,range(SOCD_COUNT))),width=5,state='readonly');box.pack(side='left');self.inputs.append(box)
        box.bind('<<ComboboxSelected>>',lambda e:self.get())
        self.button(bar,'Get',self.get);self.button(bar,'Set / Save',self.set,'Accent.TButton');self.button(bar,'Clear',self.clear);self.button(bar,'Clear All',self.clear_all);self.button(bar,'Read all 120',self.read_all)
        form=ttk.Frame(root);form.pack(fill='x',pady=(9,4))
        for c,t in enumerate(('Input','Profile','Layer','Physical key')):ttk.Label(form,text=t,foreground=app.SUB).grid(row=0,column=c,padx=6,pady=4,sticky='w')
        self.endpoints=[]
        for i,(title,position) in enumerate((('Key A (Primary)',(1,3)),('Key B (Secondary)',(3,3))),1):
            pv=tk.StringVar(value='1');lv=tk.StringVar(value='0');kv=tk.StringVar(value=SOCD_KEY_LABELS[position]);self.endpoints.append((pv,lv,kv))
            ttk.Label(form,text=title,font=('Segoe UI',10,'bold')).grid(row=i,column=0,sticky='w',padx=6,pady=5)
            for col,var,vals,width in ((1,pv,('1','2','3'),6),(2,lv,('0','1','2'),6),(3,kv,tuple(SOCD_LABEL_POS),36)):
                b=ttk.Combobox(form,textvariable=var,values=vals,width=width,state='readonly');b.grid(row=i,column=col,padx=6,pady=5,sticky='ew');self.inputs.append(b)
        form.columnconfigure(3,weight=1)
        row=ttk.Frame(root);row.pack(fill='x',pady=5)
        ttk.Label(row,text='Mode').pack(side='left',padx=(0,8));b=ttk.Combobox(row,textvariable=self.mode,values=SOCD_MODES,state='readonly',width=31);b.pack(side='left');self.inputs.append(b)
        ttk.Label(row,text='Presets:').pack(side='left',padx=(15,3));self.button(row,'A / D',lambda:self.preset((1,3),(3,3)));self.button(row,'W / S',lambda:self.preset((2,2),(2,3)));self.button(row,'Left / Right',lambda:self.preset((11,5),(13,5)))
        ttk.Label(root,textvariable=self.summary,foreground=app.SUB).pack(anchor='w',pady=(6,3))
        grid=ttk.Frame(root);grid.pack(fill='both',expand=True)
        self.table=ttk.Treeview(grid,columns=('g','a','b','mode'),show='headings',height=7,selectmode='browse')
        for col,title,width in (('g','Group',65),('a','Key A',245),('b','Key B',245),('mode','Mode',200)):
            self.table.heading(col,text=title);self.table.column(col,width=width,minwidth=60,stretch=col!='g',anchor='w')
        scroll=ttk.Scrollbar(grid,orient='vertical',command=self.table.yview);self.table.configure(yscrollcommand=scroll.set);scroll.pack(side='right',fill='y');self.table.pack(side='left',fill='both',expand=True)
        self.table.bind('<Double-1>',self.row_selected)
        for i in range(SOCD_COUNT):self.table.insert('', 'end',iid=str(i),values=(i,'Not read','Not read','--'))
        ttk.Label(root,textvariable=app.live,foreground='#91e6cd').pack(anchor='w',pady=(9,2))
        ttk.Label(root,textvariable=self.live,foreground='#66dfbb',font=('Segoe UI',11,'bold'),wraplength=850).pack(anchor='w',pady=3)
        ttk.Label(root,textvariable=app.storage,foreground='#a7d8bd').pack(anchor='w')
        ttk.Label(root,textvariable=self.status,foreground=app.SUB,wraplength=850).pack(anchor='w',pady=3)
        ttk.Label(root,text='Choose a group and Set / Save. Release all keys before writing. For physical Fn use Auto in the main window. Live output shows firmware arbitration, not OS delivery.',foreground=app.SUB,wraplength=850).pack(anchor='w',pady=(3,0))
        # Physical keyboard test must not navigate the form while held.
        app.install_key_guard(self.win);self.sync()
    def button(self,parent,label,fn,style='TButton'):
        b=ttk.Button(parent,text=label,command=fn,style=style);b.pack(side='left',padx=3);self.controls.append(b)
    def sync(self):
        ready=self.app.connected and not self.app.busy and self.app.caps.get('socd')
        for b in self.controls:b.configure(state='normal' if ready else 'disabled')
        for b in self.inputs:b.configure(state='readonly' if ready else 'disabled')
    def group_id(self):return int(self.group.get())
    def submit(self,task,*args):
        if not self.app.connected or self.app.busy or not self.app.caps.get('socd'):return
        self.status.set(task.replace('_',' ').upper()+' ...');self.app.job(task,*args)
    def get(self):self.submit('socd_get',self.group_id())
    def read_all(self):self.submit('socd_all',self.group_id())
    def preset(self,a,b):
        for (p,l,k),pos in zip(self.endpoints,(a,b)):
            p.set(str(self.app.view[0]));l.set(str(self.app.view[1]));k.set(SOCD_KEY_LABELS[pos])
        self.status.set('Preset staged in the form. Click Set / Save to apply.')
    def set(self):
        try:
            vals=[]
            for p,l,key in self.endpoints:vals.extend((int(p.get()),int(l.get()),*SOCD_LABEL_POS[key.get()]))
            cfg=tuple(vals+[int(self.mode.get().split()[0])]);group=self.group_id()
            if not valid_socd(cfg):raise ValueError('Choose two distinct physical keys.')
        except (KeyError,ValueError) as e:messagebox.showerror('SOCD Settings',str(e),parent=self.win);return
        self.submit('socd_set',group,cfg)
    def clear(self):
        group=self.group_id()
        if messagebox.askyesno('Clear SOCD group',f'Clear group {group}?',parent=self.win):self.submit('socd_clear',group,group)
    def clear_all(self):
        if messagebox.askyesno('Clear all SOCD','Clear all 120 SOCD groups? Keymaps will not be changed.',parent=self.win):self.submit('socd_clear',255,self.group_id())
    def row_selected(self,event):
        if self.app.busy:return
        row=self.table.identify_row(event.y)
        if row:self.group.set(row);self.get()
    def endpoint_text(self,e):
        p,l,r,col=e;return f'P{p} L{l}  '+SOCD_KEY_LABELS.get((r,col),f'R{r} S{col}')
    def update_row(self,g,cfg,flags):
        self.data[g]=(cfg,flags)
        vals=(g,'--','--','4  Cleared') if cfg==SOCD_EMPTY else (g,self.endpoint_text(cfg[:4]),self.endpoint_text(cfg[4:8]),SOCD_MODES[cfg[8]])
        self.table.item(str(g),values=vals)
    def update_summary(self):
        configured=sum(cfg!=SOCD_EMPTY for cfg,flags in self.data.values());enabled=sum(cfg[8]!=4 for cfg,flags in self.data.values())
        self.summary.set(f'{len(self.data)} / 120 read  |  {configured} configured  |  {enabled} enabled')
    def load_all(self,data):
        for g,(cfg,flags) in data.items():self.update_row(g,cfg,flags)
        self.update_summary();self.status.set('All 120 groups read from device.')
        if self.group_id() in data:self.fill(self.group_id(),*data[self.group_id()])
    def fill(self,g,cfg,flags):
        if cfg==SOCD_EMPTY:
            for (p,l,key),pos in zip(self.endpoints,((1,3),(3,3))):
                p.set(str(self.app.view[0]));l.set(str(self.app.view[1]));key.set(SOCD_KEY_LABELS[pos])
            self.mode.set(SOCD_MODES[4])
        else:
            for (p,l,key),e in zip(self.endpoints,(cfg[:4],cfg[4:8])):
                p.set(str(e[0]));l.set(str(e[1]));key.set(SOCD_KEY_LABELS.get(tuple(e[2:4]),f'R{e[2]} S{e[3]} (unpopulated)'))
            self.mode.set(SOCD_MODES[cfg[8]])
        self.table.selection_set(str(g));self.table.see(str(g));self.live_group(g,cfg,flags)
    def load_group(self,g,cfg,flags):
        self.update_row(g,cfg,flags);self.update_summary()
        if g==self.group_id():self.fill(g,cfg,flags);self.status.set(f'Group {g} readback verified.' if cfg!=SOCD_EMPTY else f'Group {g} is cleared. Select mode and keys to configure.')
    def live_group(self,g,cfg,flags):
        if g!=self.group_id():return
        if cfg==SOCD_EMPTY:self.live.set(f'G{g:03d}  |  Cleared / disabled');return
        pressed=' / '.join(f'{n}: '+('DOWN' if flags&bit else 'idle') for n,bit in (('A',1),('B',2)))
        allowed=' + '.join(n for n,bit in (('A',4),('B',8)) if flags&bit) or 'None'
        self.live.set(f'G{g:03d}  |  {pressed}  |  Output allowed: {allowed}  |  {SOCD_MODES[cfg[8]]}')
    def close(self):
        self.app.worker.jobs.put(('socd_unwatch',()));self.app.socd_page=None;self.win.destroy()


class MacroPage:
    """Visual draft editor. All changes commit through the existing macro_write API."""
    def __init__(self,app):
        self.app=app;self.win=tk.Toplevel(app.root);self.win.title('Macro Key Settings - '+VERSION)
        self.win.geometry(f'{min(1120,self.win.winfo_screenwidth()-50)}x{min(800,self.win.winfo_screenheight()-80)}')
        self.win.minsize(min(990,self.win.winfo_screenwidth()-50),min(660,self.win.winfo_screenheight()-80));self.win.configure(bg=app.BG)
        self.rows=[];self.saved_rows=[];self.loaded_slot=None;self.verified=False;self.pending_task=None
        self.device_buttons=[];self.edit_buttons=[];self.edit_inputs=[]
        self.index=tk.StringVar(value='1');self.count=tk.StringVar(value='0');self.summary=tk.StringVar(value='Read a Macro slot to begin.')
        self.live=tk.StringVar(value='Macro Status: Idle');self.status=tk.StringVar(value='Changes are local until Write Macro.')
        self.dtype=tk.StringVar(value='FIXED');self.delay=tk.StringVar(value='100');self.action=tk.StringVar(value='PRESS');self.code=tk.StringVar(value='0004');self.hold=tk.StringVar(value='50')
        self.preset_delay=tk.StringVar(value='100');self.preset_action=tk.StringVar(value='PRESS');self.edit_label=tk.StringVar(value='New step')
        root=ttk.Frame(self.win,padding=14);root.pack(fill='both',expand=True)
        ttk.Label(root,text='MACRO KEY SETTINGS',font=('Segoe UI',20,'bold')).pack(anchor='w')
        ttk.Label(root,text='10 slots  |  180 steps per slot  |  Visual step editor  |  Firmware playback + RRAM',foreground=app.SUB).pack(anchor='w',pady=(0,7))
        bar=ttk.Frame(root);bar.pack(fill='x',pady=3);ttk.Label(bar,text='Macro Index').pack(side='left')
        self.slot_box=ttk.Combobox(bar,textvariable=self.index,values=tuple(map(str,range(1,11))),width=4,state='readonly');self.slot_box.pack(side='left',padx=6);self.slot_box.bind('<<ComboboxSelected>>',self.switch_slot)
        self.button(bar,'Read Macro',self.read,device=True);self.write_btn=self.button(bar,'Write Macro',self.write,'Accent.TButton');self.button(bar,'Delete Macro',self.delete,device=True)
        self.button(bar,'Get Count',lambda:self.submit('macro_count',self.slot()),device=True)
        ttk.Label(bar,textvariable=self.summary,foreground='#91e6cd').pack(side='right')
        # Compose without typing a script. A single key, or a chord, can be
        # entered as a name, four-digit hex value, or a selected named usage.
        ttk.Separator(root).pack(fill='x',pady=(6,6));ttk.Label(root,text='STEP BUILDER',font=('Segoe UI',12,'bold')).pack(anchor='w')
        bar=ttk.Frame(root);bar.pack(fill='x',pady=3)
        ttk.Label(bar,text='Key / combo').pack(side='left');self.key_box=self.combo(bar,self.code,MACRO_KEY_CHOICES,29,editable=True)
        ttk.Label(bar,text='Action').pack(side='left',padx=(8,0));self.combo(bar,self.action,('PRESS','RELEASE','NONE'),10)
        ttk.Label(bar,text='Delay type').pack(side='left',padx=(8,0));self.combo(bar,self.dtype,MACRO_TYPES,9)
        bar=ttk.Frame(root);bar.pack(fill='x',pady=3)
        ttk.Label(bar,text='Before (ms)').pack(side='left');self.entry(bar,self.delay,7)
        ttk.Label(bar,text='Hold (ms)').pack(side='left',padx=(8,0));self.entry(bar,self.hold,7)
        self.button(bar,'Add tap / combo',self.add_tap,'Accent.TButton');self.button(bar,'Add step',self.add_step);self.button(bar,'Add delay',self.add_delay);self.button(bar,'Update selected',self.update_step)
        ttk.Label(root,text='Enter A, 0004, 10E9 or Ctrl+C. Tap/combo adds both actions; RANDOM waits 0..N ms before the event.',foreground=app.SUB).pack(anchor='w',pady=(1,6))
        # Step table: display actual wire-level steps rather than compressing
        # chords, so any saved Macro round-trips without changing its meaning.
        bar=ttk.Frame(root);bar.pack(fill='x',pady=(1,4));ttk.Label(bar,text='MACRO STEPS',font=('Segoe UI',12,'bold')).pack(side='left');ttk.Label(bar,textvariable=self.edit_label,foreground=app.SUB).pack(side='right')
        frame=ttk.Frame(root);frame.pack(fill='both',expand=True)
        style=ttk.Style(self.win);style.configure('Macro.Treeview',background=app.PANEL,fieldbackground=app.PANEL,foreground=app.TEXT,rowheight=27,font=('Segoe UI',10));style.configure('Macro.Treeview.Heading',font=('Segoe UI',10,'bold'));style.map('Macro.Treeview',background=[('selected','#356381')],foreground=[('selected','white')])
        self.table=ttk.Treeview(frame,columns=('step','key','hex','action','type','delay'),show='headings',selectmode='browse',height=4,style='Macro.Treeview')
        for c,title,width,stretch in [('step','Step',56,False),('key','Key / function',250,True),('hex','Keycode',92,False),('action','Action',105,False),('type','Delay type',105,False),('delay','Delay (ms)',120,True)]:
            self.table.heading(c,text=title);self.table.column(c,width=width,minwidth=width//2,stretch=stretch,anchor='w' if c=='key' else 'center')
        self.table.tag_configure('wait',foreground='#f5bc55');self.table.tag_configure('release',foreground='#a7c0d1')
        scroll=ttk.Scrollbar(frame,orient='vertical',command=self.table.yview);self.table.configure(yscrollcommand=scroll.set);self.table.pack(side='left',fill='both',expand=True);scroll.pack(side='right',fill='y')
        self.table.bind('<<TreeviewSelect>>',self.select_step);self.table.bind('<Double-1>',lambda e:self.key_box.focus_set())
        bar=ttk.Frame(root);bar.pack(fill='x',pady=(6,3))
        self.button(bar,'Move up',lambda:self.move(-1));self.button(bar,'Move down',lambda:self.move(1));self.button(bar,'Duplicate',self.duplicate);self.button(bar,'Clear step',self.clear_step);self.button(bar,'Remove step',self.remove_step);self.button(bar,'Clear draft',self.clear_draft)
        bar=ttk.Frame(root);bar.pack(fill='x',pady=3)
        ttk.Label(bar,text='Step count').pack(side='left');self.entry(bar,self.count,5);self.button(bar,'Set count',self.set_count)
        ttk.Label(bar,text='Delay (ms)').pack(side='left',padx=(8,0));self.entry(bar,self.preset_delay,6);self.button(bar,'Apply delay to all',self.apply_delay)
        ttk.Label(bar,text='Action').pack(side='left',padx=(8,0));self.combo(bar,self.preset_action,MACRO_EVENTS,8);self.button(bar,'Apply to all',self.apply_action)
        bar=ttk.Frame(root);bar.pack(fill='x',pady=3);self.button(bar,'Insert A/B example',self.example);self.button(bar,'Import text',self.import_text)
        self.export_btn=ttk.Button(bar,text='Export / Copy text',command=self.export_text);self.export_btn.pack(side='left',padx=3)
        ttk.Label(bar,text='All edits stay local until Write Macro.',foreground=app.SUB).pack(side='right')
        footer=ttk.Frame(root);footer.pack(side='bottom',fill='x',before=root.winfo_children()[0])
        ttk.Separator(footer).pack(fill='x',pady=(5,3));bar=ttk.Frame(footer);bar.pack(fill='x',pady=(1,2));ttk.Label(bar,textvariable=self.live,foreground='#91e6cd',font=('Segoe UI',11,'bold')).pack(side='left');self.button(bar,'Stop playback',lambda:self.submit('macro_cancel'),device=True)
        ttk.Label(footer,textvariable=self.status,foreground=app.SUB,wraplength=950).pack(fill='x')
        self.win.protocol('WM_DELETE_WINDOW',self.close);self.sync()
    def button(self,parent,label,fn,style='TButton',device=False):
        b=ttk.Button(parent,text=label,command=fn,style=style);b.pack(side='left',padx=3);(self.device_buttons if device else self.edit_buttons).append(b);return b
    def entry(self,parent,var,width):
        e=ttk.Entry(parent,textvariable=var,width=width);e.pack(side='left',padx=5);self.edit_inputs.append((e,'normal'));return e
    def combo(self,parent,var,values,width,editable=False):
        state='normal' if editable else 'readonly';e=ttk.Combobox(parent,textvariable=var,values=values,width=width,state=state);e.pack(side='left',padx=5);self.edit_inputs.append((e,state));return e
    @property
    def dirty(self):return self.rows!=self.saved_rows
    def sync(self):
        enabled=self.app.connected and self.app.caps.get('macro') and not self.app.busy
        editable=enabled and self.verified and self.loaded_slot==self.slot()
        for b in self.device_buttons:b.configure(state='normal' if enabled else 'disabled')
        for b in self.edit_buttons:b.configure(state='normal' if editable else 'disabled')
        for w,state in self.edit_inputs:w.configure(state=state if editable else 'disabled')
        self.slot_box.configure(state='readonly' if enabled else 'disabled')
        self.export_btn.configure(state='normal' if not self.app.busy else 'disabled')
        self.refresh_summary()
    def slot(self):return int(self.index.get())-1
    def refresh_summary(self):
        saved=str(len(self.saved_rows)) if self.verified else '--'
        self.summary.set(f'{len(self.rows)}/180 steps  |  Saved: {saved}'+('  |  UNSAVED' if self.dirty else ''))
    def error(self,e):messagebox.showerror('Macro Settings',str(e),parent=self.win)
    def submit(self,task,*args):
        if self.app.busy or not self.app.connected:return
        self.pending_task=task;self.status.set('Working ...');self.app.job(task,*args)
    def replace_ok(self):return not self.dirty or messagebox.askyesno('Discard local draft?','Replace local unsaved steps with device values?',parent=self.win)
    def switch_slot(self,event=None):
        target=self.slot()
        # Keep the old slot identity until a successful device read, so an
        # unsuccessful read can never redirect a write to a different slot.
        if self.loaded_slot is not None:self.index.set(str(self.loaded_slot+1))
        if target==self.loaded_slot and self.verified:return
        if self.replace_ok():self.submit('macro_read',target)
    def read(self):
        if self.replace_ok():self.submit('macro_read',self.slot())
    def write(self):
        if not self.verified or self.loaded_slot!=self.slot():self.error('Read the selected Macro before writing.');return
        if messagebox.askyesno('Write Macro',f'Save {len(self.rows)} steps to Macro {self.slot()+1}? Release all physical keys and keep USB connected.',parent=self.win):self.submit('macro_write',self.slot(),self.steps())
    def delete(self):
        if messagebox.askyesno('Delete Macro',f'Delete saved Macro {self.slot()+1} and its local draft?',parent=self.win):self.submit('macro_delete',self.slot())
    def steps(self):return list(self.rows)
    def replace_rows(self,steps,select=None):
        steps=list(steps)
        if len(steps)>MACRO_STEPS or not all(map(macro_valid,steps)):raise ValueError('Invalid Macro or more than 180 steps.')
        self.rows=steps;self.table.delete(*self.table.get_children())
        for i,(t,d,a,k) in enumerate(steps):
            self.table.insert('','end',iid=str(i),values=(i,'Delay only' if a==0 else action_name(k),f'{k:04X}',MACRO_EVENTS[a],MACRO_TYPES[t],d),tags=('wait' if a==0 else 'release' if a==2 else 'press',))
        self.count.set(str(len(steps)));self.refresh_summary()
        if select is not None and 0<=select<len(steps):
            self.table.selection_set(str(select));self.table.focus(str(select));self.table.see(str(select));self.select_step()
        else:self.edit_label.set('New step')
    def change(self,steps,select=None):
        self.replace_rows(steps,select);self.status.set('Local draft updated. Click Write Macro to save and verify RRAM.' if self.dirty else 'Draft matches last device readback.')
    def selected(self):
        ids=self.table.selection();return int(ids[0]) if ids and int(ids[0])<len(self.rows) else None
    def require_selected(self):
        i=self.selected()
        if i is None:raise ValueError('Select a step in the table first.')
        return i
    def select_step(self,event=None):
        i=self.selected()
        if i is not None:self.show_step(i,self.rows[i])
    def show_step(self,i,step):
        t,d,a,k=step;self.dtype.set(MACRO_TYPES[t]);self.delay.set(str(d));self.action.set(MACRO_EVENTS[a]);self.code.set(f'{k:04X}');self.edit_label.set(f'Selected step {i} — Update selected to apply changes')
    def delay_fields(self):
        t=MACRO_TYPES.index(self.dtype.get());d=int(self.delay.get(),10)
        if not 0<=d<=65535:raise ValueError('Delay must be 0..65535 ms.')
        return t,d
    def step_fields(self):
        t,d=self.delay_fields();a=MACRO_EVENTS.index(self.action.get());k=0 if a==0 else macro_key_value(self.code.get())
        step=(t,d,a,k);macro_bytes(step);return step
    def append(self,steps):
        # Append after the last row; explicit move controls handle reordering.
        # Do not overwrite the builder inputs after adding: successive taps
        # can reuse the same delay/hold settings without manual restoration.
        data=self.rows+list(steps);self.change(data)
        if data:self.table.see(str(len(data)-1))
    def add_step(self):
        try:self.append([self.step_fields()])
        except ValueError as e:self.error(e)
    def add_tap(self):
        try:
            t,d=self.delay_fields();self.append(macro_tap_steps(self.code.get(),t,d,int(self.hold.get(),10)))
        except ValueError as e:self.error(e)
    def add_delay(self):
        try:t,d=self.delay_fields();self.append([(t,d,0,0)])
        except ValueError as e:self.error(e)
    def update_step(self):
        try:i=self.require_selected();rows=self.steps();rows[i]=self.step_fields();self.change(rows,i)
        except ValueError as e:self.error(e)
    def move(self,delta):
        try:
            i=self.require_selected();j=i+delta
            if 0<=j<len(self.rows):rows=self.steps();rows[i],rows[j]=rows[j],rows[i];self.change(rows,j)
        except ValueError as e:self.error(e)
    def duplicate(self):
        try:i=self.require_selected();rows=self.steps();rows.insert(i+1,rows[i]);self.change(rows,i+1)
        except ValueError as e:self.error(e)
    def clear_step(self):
        try:i=self.require_selected();rows=self.steps();rows[i]=MACRO_EMPTY;self.change(rows,i)
        except ValueError as e:self.error(e)
    def remove_step(self):
        try:i=self.require_selected();rows=self.steps();rows.pop(i);self.change(rows,min(i,len(rows)-1))
        except ValueError as e:self.error(e)
    def clear_draft(self):
        if self.rows and messagebox.askyesno('Clear draft','Clear all local steps? Device values stay unchanged until Write Macro.',parent=self.win):self.change([])
    def set_count(self):
        try:
            n=int(self.count.get(),10)
            if not 0<=n<=180:raise ValueError('Count must be 0..180.')
            if n<len(self.rows) and not messagebox.askyesno('Truncate draft',f'Remove the last {len(self.rows)-n} local steps?',parent=self.win):self.count.set(str(len(self.rows)));return
            self.change(self.rows[:n]+[MACRO_EMPTY]*max(0,n-len(self.rows)))
        except ValueError as e:self.error(e);self.count.set(str(len(self.rows)))
    def apply_delay(self):
        try:
            d=int(self.preset_delay.get(),10)
            if not 0<=d<=65535:raise ValueError('Delay must be 0..65535 ms.')
            self.change([(t,d,a,k) for t,_,a,k in self.rows],self.selected())
        except ValueError as e:self.error(e)
    def apply_action(self):
        try:
            a=MACRO_EVENTS.index(self.preset_action.get());rows=[(t,d,a,0 if a==0 else k) for t,d,_,k in self.rows]
            if not all(map(macro_valid,rows)):raise ValueError('Delay-only rows must have a valid key before converting to PRESS/RELEASE.')
            if self.rows and messagebox.askyesno('Apply action','Change the action of all draft steps? Check press/release pairs before saving.',parent=self.win):self.change(rows,self.selected())
        except ValueError as e:self.error(e)
    def example(self):
        try:self.append(macro_tap_steps('A',0,100,100)+macro_tap_steps('B',0,100,100))
        except ValueError as e:self.error(e)
    def text_dialog(self,importing):
        w=tk.Toplevel(self.win);w.title('Import Macro text' if importing else 'Export Macro text');w.geometry('720x460');w.transient(self.win)
        f=ttk.Frame(w,padding=12);f.pack(fill='both',expand=True);ttk.Label(f,text='FIXED / RANDOM  DELAY_MS  PRESS / RELEASE / NONE  HEX KEYCODE').pack(anchor='w')
        text=tk.Text(f,font=('Consolas',11),wrap='none',undo=True);text.pack(fill='both',expand=True,pady=7);text.insert('1.0','' if importing else macro_text(self.rows))
        b=ttk.Frame(f);b.pack(fill='x')
        def paste():
            try:
                steps=macro_parse(text.get('1.0','end'))
                if self.app.busy or not self.verified or not self.app.connected:raise ValueError('Device not ready. Read the slot first.')
                self.append(steps);w.destroy()
            except ValueError as e:messagebox.showerror('Import Macro',str(e),parent=w)
        def copy():w.clipboard_clear();w.clipboard_append(text.get('1.0','end-1c'));w.update();w.destroy()
        ttk.Button(b,text='Append to draft' if importing else 'Copy all',command=paste if importing else copy).pack(side='left');ttk.Button(b,text='Close',command=w.destroy).pack(side='right');w.grab_set();text.focus_set()
        if not importing:text.configure(state='disabled')
    def import_text(self):self.text_dialog(True)
    def export_text(self):self.text_dialog(False)
    def load(self,i,steps,saved=False):
        self.loaded_slot=i;self.verified=True;self.index.set(str(i+1));self.saved_rows=list(steps);self.replace_rows(steps)
        self.dtype.set('FIXED');self.delay.set('100');self.action.set('PRESS');self.code.set('0004');self.hold.set('50')
        self.status.set(f'Macro {i+1}: {len(steps)} steps. '+('SAVED and verified.' if saved else 'Device readback complete.'));self.sync()
    def show_count(self,i,n):self.status.set(f'Macro {i+1}: {n} steps saved on device; {len(self.rows)} in local draft.')
    def show_live(self,data):
        active,pos,total,editing=data;self.live.set('Macro Status: '+(f'Playing M{active+1}: {pos}/{total}' if active!=255 else f'Editing M{editing+1}' if editing!=255 else 'Idle'))
    def disconnected(self):
        self.verified=False;self.live.set('Disconnected - no live data');self.status.set('Local draft retained. Reconnect and Read Macro before editing or writing. Export text to preserve the draft.');self.sync()
    def operation_error(self,e):
        if self.pending_task in ('macro_write','macro_delete'):
            self.verified=False;self.status.set('ERROR: '+e+' | Draft retained. Export it, then read actual device values before retrying.')
        else:self.status.set('ERROR: '+e)
        self.sync()
    def finish_task(self):self.pending_task=None;self.sync()
    def close(self):
        if self.app.busy:return
        if self.dirty and not messagebox.askyesno('Close Macro','Discard local unsaved Macro steps?',parent=self.win):return
        self.app.worker.jobs.put(('macro_unwatch',()));self.app.macro_page=None;self.win.destroy()


class DFUPage:
    def __init__(self,app):
        self.app=app;self.win=tk.Toplevel(app.root);self.win.title('Firmware Update (USB / BLE) - '+VERSION+(' [DEMO]' if app.demo else ''))
        self.win.configure(bg=app.BG);self.win.geometry('900x680');self.win.minsize(740,620)
        self.win.protocol('WM_DELETE_WINDOW',self.close)
        self.blob=None;self.pkg=None;self.cancel=threading.Event();self.uploading=False
        self.was_staged=False;self.staged_lost=False
        self.path=tk.StringVar(value='No .kdf selected');self.pkgtext=tk.StringVar(value='Select a signed update package (not HEX).')
        self.dev=tk.StringVar(value='Reading device status ...');self.detail=tk.StringVar(value='');self.msg=tk.StringVar(value='Connect a MCUboot-enabled keyboard.');self.progress=tk.StringVar(value='0 / 0 bytes')
        body=ttk.Frame(self.win,padding=20);body.pack(fill='both',expand=True)
        ttk.Label(body,text='FIRMWARE UPDATE (USB / BLE)',font=('Segoe UI',21,'bold')).pack(anchor='w')
        ttk.Label(body,text='Signed KDF  |  Upgrade / downgrade  |  Trial / confirm / revert'+('  |  DEMO - no flash' if app.demo else ''),foreground=app.SUB).pack(anchor='w',pady=(2,14))
        dev=ttk.Frame(body,padding=(0,5));dev.pack(fill='x')
        ttk.Label(dev,textvariable=self.dev,font=('Segoe UI',13,'bold'),foreground='#91e6cd').pack(side='left')
        self.status_btn=ttk.Button(dev,text='Get Status',command=lambda:app.job('dfu_info'));self.status_btn.pack(side='right')
        ttk.Label(body,textvariable=self.detail,foreground=app.SUB,wraplength=800).pack(anchor='w',pady=(0,12))
        ttk.Separator(body).pack(fill='x',pady=6)
        ttk.Label(body,text='1  SELECT SIGNED UPDATE PACKAGE',font=('Segoe UI',11,'bold')).pack(anchor='w',pady=(4,6))
        row=ttk.Frame(body);row.pack(fill='x')
        self.browse=ttk.Button(row,text='Browse .kdf',command=self.choose);self.browse.pack(side='left')
        ttk.Label(row,textvariable=self.path,wraplength=660).pack(side='left',padx=10)
        ttk.Label(body,textvariable=self.pkgtext,foreground=app.SUB,wraplength=800).pack(anchor='w',pady=(8,14))
        ttk.Label(body,text='2  TRANSFER TO INACTIVE SLOT AND VERIFY',font=('Segoe UI',11,'bold')).pack(anchor='w')
        row=ttk.Frame(body);row.pack(fill='x',pady=6)
        self.upload_btn=ttk.Button(row,text='Upload / Verify',style='Accent.TButton',command=self.upload);self.upload_btn.pack(side='left')
        self.cancel_btn=ttk.Button(row,text='Cancel upload',command=self.cancel.set);self.cancel_btn.pack(side='left',padx=6)
        self.abort_btn=ttk.Button(row,text='Abort staged image',command=self.abort);self.abort_btn.pack(side='left',padx=6)
        ttk.Label(row,textvariable=self.progress,foreground=app.SUB).pack(side='right')
        self.pb=ttk.Progressbar(body,maximum=100);self.pb.pack(fill='x',pady=(0,14))
        ttk.Label(body,text='3  TEST BOOT / CONFIRM',font=('Segoe UI',11,'bold')).pack(anchor='w')
        row=ttk.Frame(body);row.pack(fill='x',pady=6)
        self.mark_btn=ttk.Button(row,text='Mark test boot',command=self.mark);self.mark_btn.pack(side='left')
        self.reboot_btn=ttk.Button(row,text='Reboot / rollback',command=self.reboot);self.reboot_btn.pack(side='left',padx=7)
        self.confirm_btn=ttk.Button(row,text='Confirm running image',style='Accent.TButton',command=self.confirm);self.confirm_btn.pack(side='left')
        ttk.Separator(body).pack(fill='x',pady=12)
        ttk.Label(body,textvariable=self.msg,foreground='#91e6cd',wraplength=790).pack(anchor='w')
        ttk.Label(body,text='Keep the selected USB or BLE link connected and release all keys during transfer. BLE: battery >=50%, keep the same BT slot; no re-pairing. First installation requires a reviewed MCUboot bootstrap via J-Link. Never use a normal HEX as an update. Reconnect after reboot and test keyboard functions before confirming. An unconfirmed trial can revert on reset.',foreground=app.SUB,wraplength=790).pack(anchor='w',pady=10)
        self.sync()
    def choose(self):
        p=filedialog.askopenfilename(parent=self.win,filetypes=[('Signed KDF package','*.kdf')])
        if not p:return
        try:
            with open(p,'rb') as f:blob=f.read(DFU_LIMIT+117)
            pkg=dfu_package(blob)
            self.blob=blob;self.pkg=pkg;self.path.set(Path(p).name)
            self.staged_lost=False
            self.msg.set('Package header and host SHA-256 checked. No data has been written.')
        except (OSError,ProtocolError) as e:
            self.blob=self.pkg=None;self.path.set('Invalid package');self.pkgtext.set(str(e));messagebox.showerror('USB DFU',str(e),parent=self.win)
        self.sync()
    def upload(self):
        if not self.pkg or self.app.busy:return
        if hasattr(self.app,'transport_choice') and self.app.transport_choice.get()!='USB' and self.pkg['release']<0x00030027:
            messagebox.showwarning('BLE DFU target','Use USB to install FW older than v0.3.0.39.',parent=self.win);return
        if self.app.drafts or (self.app.macro_page and self.app.macro_page.dirty):
            messagebox.showwarning('Unsaved drafts','Save or discard local drafts before firmware update.',parent=self.win);return
        d=self.app.dfu_state or {}
        reason=dfu_update_error(self.pkg,d)
        if reason:
            messagebox.showwarning('Update not ready',reason,parent=self.win);return
        down=self.pkg['release']<d['release']
        direction='DOWNGRADE' if down else 'UPGRADE'
        text=(f'{direction}: {dfu_display_release(d["release"])} -> {dfu_display_release(self.pkg["release"])}?\n\n'
              'Upload the signed image to the inactive slot. This does NOT mark or reboot. Keep the selected USB/BLE link connected and release all keys.')
        if getattr(self.app,'diagnostic',False) or self.app.target_choice.get()=='JP_WIRELESS':
            text+='\n\nUse only a JP_WIRELESS signed KDF from the reviewed release. Do not select JP_WIRE firmware.'
        if down:
            text+='\n\nBack up settings first. Older firmware may not support future schema changes or further downgrades. Confirm only after testing the trial image.'
        if not messagebox.askyesno(direction+' signed firmware',text,parent=self.win):return
        self.cancel.clear();self.uploading=True;self.was_staged=False;self.staged_lost=False;self.pb['value']=0;self.progress.set('0 bytes');self.app.job('dfu_upload',self.blob,self.cancel);self.sync()
    def abort(self):
        if messagebox.askyesno('Abort','Discard the pre-mark transfer? Current running firmware is unchanged.',parent=self.win):
            self.was_staged=False;self.staged_lost=False;self.app.job('dfu_abort')
    def mark(self):
        if messagebox.askyesno('Mark test boot','Mark the verified staged image for ONE trial boot? The next reset can activate it. Do not confirm until testing.',parent=self.win):self.app.job('dfu_test')
    def reboot(self):
        d=self.app.dfu_state or {}
        text='Reset unconfirmed trial and revert to prior image?' if not d.get('confirmed',True) else 'Reboot into the marked test image? Reconnect and verify version, then test the keyboard.'
        if messagebox.askyesno('Reboot',text,parent=self.win):self.app.job('dfu_reboot')
    def confirm(self):
        text=('Have you verified the new firmware version and actual Wireless GPIO/USB Debug behavior? Confirm makes this image permanent. Do not confirm a failing trial.' if getattr(self.app,'diagnostic',False) else 'Have you verified the new firmware version, keyboard reports, encoder, profile/layer and saved settings? Confirm makes this image permanent. Do not confirm a failing trial.')
        if messagebox.askyesno('Confirm firmware',text,parent=self.win):self.app.job('dfu_confirm')
    def sync(self):
        d=self.app.dfu_state or {};available=self.app.connected and not self.app.busy
        ready=d.get('ready',False) and not d.get('rc');idle=d.get('idle',False);confirmed=d.get('confirmed',False);state=d.get('state',-1);swap=d.get('swap',0)
        if d and d['rc']==-95 and not d['capacity']:
            self.dev.set('DFU not enabled in this direct-boot build');self.detail.set('Install the reviewed MCUboot bootstrap first. Ordinary HEX cannot be uploaded over USB.')
        elif d:
            self.dev.set(f'FW {dfu_display_release(d["release"])}  |  '+('CONFIRMED' if confirmed else 'TRIAL / NOT CONFIRMED')+'  |  '+DFU_STATES[state])
            self.detail.set(f'DFU ready: {ready}  |  Capacity: {d["capacity"]:,} bytes  |  Storage ready: {d["storage"]}  |  Keyboard idle: {idle}  |  Swap: {swap}  |  rc: {d["rc"]}\nUpdate policy: '+('Upgrade + downgrade (>= 0.2.5.14)' if d.get('downgrade') else 'Upgrade only (running FW)'))
        else:self.dev.set('Device status unavailable');self.detail.set('Connect / Get Status to inspect DFU support.')
        if hasattr(self.app,'transport_choice') and self.app.transport_choice.get()!='USB':
            self.detail.set(self.detail.get()+'\nBLE: fresh SOC >=50%, battery >=3.80 V; target >=0.3.0.39. Stay on the same BT slot.')
        if d:
            if state in (1,2,3):
                self.was_staged=True
            elif state==0 and confirmed and self.was_staged:
                self.staged_lost=True;self.was_staged=False
            elif state in (4,5,7) or not confirmed:
                self.was_staged=False;self.staged_lost=False
            if state==0:
                self.pb['value']=0;self.progress.set('0 / 0 bytes (device Idle)')
            elif state in (1,2,3,4,5):
                n=d['size'];i=d['written']
                self.pb['value']=i*100/max(n,1);self.progress.set(f'{i:,} / {n:,} bytes')
            if self.staged_lost:
                self.detail.set(self.detail.get()+'\nPrevious staging session ended; no test boot was marked. Inspect RTT before a new upload.')
            elif state==3 and not ready:
                self.detail.set(self.detail.get()+'\nVerified image retained; waiting for valid power / safety status.')
        if self.pkg:
            pkg=self.pkg
            address='ROM_FIXED @ 0x10000' if pkg['flags']==DFU_IMAGE_F_ROM_FIXED else 'Standard swap image'
            notice=('Local remap drafts are retained. Close updater to save/discard them, or use Discard drafts on the main screen.' if self.app.drafts else dfu_package_notice(pkg,d))
            self.pkgtext.set(f'Version {dfu_display_release(pkg["release"])}  |  {pkg["size"]:,} bytes  |  {address}\nSHA-256 {pkg["digest"]}\n{notice}')
        upload=bool(available and self.pkg and not self.app.drafts and dfu_update_error(self.pkg,d) is None)
        for b,on in ((self.status_btn,available),(self.browse,not self.app.busy),(self.upload_btn,upload),(self.cancel_btn,self.app.busy and self.uploading),(self.abort_btn,available and ready and confirmed and (state in (1,2,3,6) or d.get('manifest',0))),(self.mark_btn,available and ready and confirmed and state==3 and idle and d.get('storage') and swap==1),(self.reboot_btn,available and (confirmed and swap==2 and state in (5,7) or not confirmed and swap==4)),(self.confirm_btn,available and ready and not confirmed and d.get('trial') and swap==4)):
            b.configure(state='normal' if on else 'disabled')
    def close(self):
        if self.app.busy:messagebox.showwarning('Busy','Device operation running; cancel upload or wait for completion.',parent=self.win);return
        if self.app.connected and not self.app.dfu_locked():
            self.closing=True;self.app.job('dfu_restore');return
        self.app.dfu_page=None;self.win.destroy()
    def finish_task(self,task):
        if task=='dfu_restore' and getattr(self,'closing',False):
            self.closing=False
            if not self.app.status.get().startswith('ERROR'):
                self.app.dfu_page=None;self.win.destroy()


class ModTapPage:
    def __init__(self,app):
        self.app=app;self.win=tk.Toplevel(app.root);self.win.title('Mod Tap 2 Keycodes - '+VERSION);self.win.configure(bg=app.BG)
        self.win.geometry(f'{min(1060,self.win.winfo_screenwidth()-80)}x{min(720,self.win.winfo_screenheight()-100)}')
        self.win.minsize(min(870,self.win.winfo_screenwidth()-40),min(580,self.win.winfo_screenheight()-70))
        self.win.protocol('WM_DELETE_WINDOW',self.close)
        self.slot=tk.StringVar(value='0');self.profile=tk.StringVar(value=str(app.view[0]));self.layer=tk.StringVar(value=str(app.view[1]));self.pos=tk.StringVar(value=SOCD_KEY_LABELS.get(app.selected,SOCD_KEY_LABELS[(4,5)]))
        self.click=tk.StringVar(value='002C  Space');self.hold=tk.StringVar(value='00E1  Left Shift');self.term=tk.StringVar(value='200');self.interrupt=tk.BooleanVar(value=True)
        self.status=tk.StringVar(value='Reading saved bindings ...');self.live=tk.StringVar(value='Runtime counters --');self.widgets=[]
        top=ttk.Frame(self.win,padding=(18,14,18,8));top.pack(fill='x')
        ttk.Label(top,text='MOD TAP 2 KEYCODES',font=('Segoe UI',21,'bold')).pack(anchor='w')
        ttk.Label(top,text='Short press = Click  |  Long press = Hold  |  128 bindings across 9 maps',foreground=app.SUB).pack(anchor='w',pady=(2,8))
        toolbar=ttk.Frame(top);toolbar.pack(fill='x')
        ttk.Label(toolbar,text='Slot (0-127)').pack(side='left');self.box(toolbar,self.slot,[str(i) for i in range(MT_COUNT)],5,True).bind('<<ComboboxSelected>>',lambda e:self.load_slot(int(self.slot.get())))
        self.button(toolbar,'Get',lambda:self.submit('mt_get',int(self.slot.get())))
        self.button(toolbar,'Read all',lambda:self.submit('mt_all'))
        self.button(toolbar,'New / unused slot',self.new_slot)
        self.button(toolbar,'Get status',lambda:self.submit('mt_info'))
        ttk.Separator(self.win).pack(fill='x',padx=18)
        editor=ttk.Frame(self.win,padding=(18,9));editor.pack(fill='x')
        r=ttk.Frame(editor);r.pack(fill='x',pady=3)
        ttk.Label(r,text='Profile').pack(side='left');self.box(r,self.profile,['1','2','3'],4,True)
        ttk.Label(r,text='Layer').pack(side='left',padx=(10,0));self.box(r,self.layer,['0','1','2'],4,True)
        ttk.Label(r,text='Physical key').pack(side='left',padx=(10,0));self.box(r,self.pos,list(SOCD_LABEL_POS),24,True)
        self.button(r,'Use main selection',self.use_main)
        r=ttk.Frame(editor);r.pack(fill='x',pady=3)
        ttk.Label(r,text='Click keycode').pack(side='left');self.box(r,self.click,MT_KEY_CHOICES,26)
        ttk.Label(r,text='Hold keycode').pack(side='left',padx=(14,0));self.box(r,self.hold,MT_KEY_CHOICES,26)
        r=ttk.Frame(editor);r.pack(fill='x',pady=3)
        ttk.Label(r,text='Tapping term (ms)').pack(side='left');e=ttk.Entry(r,textvariable=self.term,width=7);e.pack(side='left',padx=5);self.widgets.append((e,'normal'))
        cb=ttk.Checkbutton(r,text='Hold on other key press (chords)',variable=self.interrupt);cb.pack(side='left',padx=10);self.widgets.append((cb,'normal'))
        self.button(r,'Set / Save',self.save,accent=True);self.button(r,'Clear slot',self.clear);self.button(r,'Clear all',self.clear_all)
        ttk.Label(editor,text='Enter a key name or 4-digit HEX. A binding overrides the original key only in its selected profile/layer; Clear restores Remap.',foreground=app.SUB,wraplength=990).pack(anchor='w',pady=5)
        table=ttk.Frame(self.win,padding=(18,4));table.pack(fill='both',expand=True)
        cols=('slot','profile','layer','physical','click','hold','term','interrupt')
        self.tree=ttk.Treeview(table,columns=cols,show='headings',selectmode='browse',height=9)
        for key,lab,w in zip(cols,('Slot','Profile','Layer','Physical key','Click','Hold','ms','Chord hold'),(48,65,55,155,145,145,65,100)):
            self.tree.heading(key,text=lab);self.tree.column(key,width=w,minwidth=40,stretch=key in ('physical','click','hold'),anchor='w')
        sb=ttk.Scrollbar(table,orient='vertical',command=self.tree.yview);self.tree.configure(yscrollcommand=sb.set);sb.pack(side='right',fill='y');self.tree.pack(fill='both',expand=True)
        self.tree.bind('<<TreeviewSelect>>',self.selected)
        footer=ttk.Frame(self.win,padding=(18,9));footer.pack(fill='x');ttk.Label(footer,textvariable=self.live,foreground='#91e6cd').pack(anchor='w');ttk.Label(footer,textvariable=self.status,foreground=app.SUB,wraplength=980).pack(anchor='w',pady=4)
        self.refresh();self.use_main();self.sync()
    def box(self,row,var,values,w,readonly=False):
        state='readonly' if readonly else 'normal';b=ttk.Combobox(row,textvariable=var,values=values,width=w,state=state);b.pack(side='left',padx=5);self.widgets.append((b,state));return b
    def button(self,row,text,command,accent=False):
        b=ttk.Button(row,text=text,command=command,style='Accent.TButton' if accent else 'TButton');b.pack(side='left',padx=4);self.widgets.append((b,'normal'));return b
    def sync(self):
        enabled=self.app.connected and not self.app.busy and self.app.mt_supported and not self.app.dfu_locked()
        for w,state in self.widgets:w.configure(state=state if enabled else 'disabled')
        if not self.app.connected:self.status.set('Disconnected - reconnect and Read all.')
    def submit(self,kind,*args):self.app.job(kind,*args)
    def close(self):
        if self.app.busy:return
        self.app.mt_page=None;self.win.destroy()
    def refresh(self):
        children=self.tree.get_children()
        if children:self.tree.delete(*children)
        for i,e in sorted(self.app.mt_cache.items()):
            if e==MT_EMPTY:continue
            p,l,r,s,h,c,t,flag=mt_fields(e,False);name=SOCD_KEY_LABELS.get((r,s),f'R{r} S{s}')
            self.tree.insert('', 'end',iid=str(i),values=(i,p,l,name,f'{c:04X} {action_name(c)}',f'{h:04X} {action_name(h)}',t,'On' if flag else 'Off'))
    def load_slot(self,i):
        self.slot.set(str(i));e=self.app.mt_cache.get(i,MT_EMPTY)
        if e==MT_EMPTY:self.status.set(f'Slot {i} empty. Enter both keycodes and Set / Save.');return
        p,l,r,s,h,c,t,f=mt_fields(e,False);self.profile.set(str(p));self.layer.set(str(l));self.pos.set(SOCD_KEY_LABELS.get((r,s),f'R{r} S{s}'));self.hold.set(f'{h:04X}  {action_name(h)}');self.click.set(f'{c:04X}  {action_name(c)}');self.term.set(str(t));self.interrupt.set(bool(f));self.status.set(f'Slot {i}: saved device binding.')
    def selected(self,event=None):
        ids=self.tree.selection()
        if ids:self.load_slot(int(ids[0]))
    def new_slot(self):
        for i in range(MT_COUNT):
            if self.app.mt_cache.get(i,MT_EMPTY)==MT_EMPTY:self.load_slot(i);return
        self.status.set('All 128 slots used. Clear or select a slot to replace.')
    def use_main(self):
        p,l=self.app.view;pos=self.app.selected if self.app.selected in PHYSICAL else (4,5)
        for i,e in self.app.mt_cache.items():
            if e[:4]==bytes((p,l,*pos)):self.load_slot(i);return
        self.new_slot();self.profile.set(str(p));self.layer.set(str(l));self.pos.set(SOCD_KEY_LABELS[pos]);self.status.set('Set Click / Hold values, then Set / Save. Original remap is retained underneath.')
    def save(self):
        try:
            i=int(self.slot.get());p=int(self.profile.get());l=int(self.layer.get());r,s=SOCD_LABEL_POS[self.pos.get()];h=mt_key_value(self.hold.get());c=mt_key_value(self.click.get());t=int(self.term.get());cfg=mt_entry(p,l,r,s,h,c,t,int(self.interrupt.get()))
            old=self.app.mt_cache.get(i,MT_EMPTY)
            if old!=MT_EMPTY and old[:4]!=cfg[:4] and not messagebox.askyesno('Replace binding',f'Replace existing slot {i}? Original Remap is not changed.',parent=self.win):return
            self.submit('mt_set',i,cfg)
        except (KeyError,ValueError,OverflowError) as e:messagebox.showerror('Mod Tap',str(e),parent=self.win)
    def clear(self):
        i=int(self.slot.get())
        if messagebox.askyesno('Clear Mod Tap',f'Clear slot {i} and restore its original Remap?',parent=self.win):self.submit('mt_clear',i)
    def clear_all(self):
        if messagebox.askyesno('Clear all Mod Tap','Clear all 128 Mod Tap bindings? Other settings are unchanged.',parent=self.win):self.submit('mt_clear',255)
    def info(self,d):
        self.live.set(f'{d["count"]}/128 saved  |  Click {d["clicks"]}  Hold {d["holds"]}  Pending {d["pending"]}  Late {d["late"]}  Skip {d["skips"]}  |  Storage {"ready" if d["ready"] else "busy"}')


class TogglePage:
    def __init__(self,app):
        self.app=app;self.win=tk.Toplevel(app.root);self.win.title('Toggle Key A - '+VERSION);self.win.configure(bg=app.BG)
        self.win.geometry(f'{min(1040,self.win.winfo_screenwidth()-80)}x{min(680,self.win.winfo_screenheight()-100)}')
        self.win.minsize(min(840,self.win.winfo_screenwidth()-40),min(540,self.win.winfo_screenheight()-70));self.win.protocol('WM_DELETE_WINDOW',self.close)
        self.slot=tk.StringVar(value='0');self.profile=tk.StringVar(value=str(app.view[0]));self.layer=tk.StringVar(value=str(app.view[1]));self.pos=tk.StringVar(value=SOCD_KEY_LABELS.get(app.selected,SOCD_KEY_LABELS[(1,3)]));self.key=tk.StringVar(value='0004  A')
        self.status=tk.StringVar(value='Reading saved bindings ...');self.live=tk.StringVar(value='Runtime state --');self.latch=tk.StringVar(value='Slot latch: --');self.widgets=[]
        top=ttk.Frame(self.win,padding=(18,14,18,8));top.pack(fill='x')
        ttk.Label(top,text='TOGGLE KEY A',font=('Segoe UI',21,'bold')).pack(anchor='w')
        ttk.Label(top,text='First press: ON / held  |  Second press: OFF / released  |  128 bindings across 9 maps',foreground=app.SUB,wraplength=980).pack(anchor='w',pady=(3,8))
        row=ttk.Frame(top);row.pack(fill='x');ttk.Label(row,text='Slot (0-127)').pack(side='left');self.box(row,self.slot,[str(i) for i in range(TG_COUNT)],5,True).bind('<<ComboboxSelected>>',lambda e:self.load_slot(int(self.slot.get())))
        self.button(row,'Get',lambda:self.submit('tg_get',int(self.slot.get())));self.button(row,'Read all',lambda:self.submit('tg_all',int(self.slot.get())));self.button(row,'New / unused slot',self.new_slot);self.button(row,'Get status',lambda:self.submit('tg_info',int(self.slot.get())))
        ttk.Separator(self.win).pack(fill='x',padx=18)
        editor=ttk.Frame(self.win,padding=(18,10));editor.pack(fill='x')
        row=ttk.Frame(editor);row.pack(fill='x',pady=3);ttk.Label(row,text='Profile').pack(side='left');self.box(row,self.profile,['1','2','3'],4,True);ttk.Label(row,text='Layer').pack(side='left',padx=(10,0));self.box(row,self.layer,['0','1','2'],4,True);ttk.Label(row,text='Physical key').pack(side='left',padx=(10,0));self.box(row,self.pos,list(SOCD_LABEL_POS),24,True);self.button(row,'Use main selection',self.use_main)
        row=ttk.Frame(editor);row.pack(fill='x',pady=4);ttk.Label(row,text='Toggle Keycode').pack(side='left');self.box(row,self.key,MT_KEY_CHOICES,27);self.button(row,'Set / Save',self.save,True);self.button(row,'Clear slot',self.clear);self.button(row,'Clear all',self.clear_all)
        ttk.Label(editor,text='Choose a physical trigger and one keyboard keycode. Toggle owns the output until the next press, even across profile/layer changes. Clear restores Remap. OS auto-repeat may occur.',foreground=app.SUB,wraplength=980).pack(anchor='w',pady=4)
        table=ttk.Frame(self.win,padding=(18,4));table.pack(fill='both',expand=True)
        cols=('slot','profile','layer','physical','key','state');self.tree=ttk.Treeview(table,columns=cols,show='headings',selectmode='browse',height=9,style='Toggle.Treeview')
        style=ttk.Style(self.win);style.configure('Toggle.Treeview',background=app.PANEL,fieldbackground=app.PANEL,foreground=app.TEXT,rowheight=27);style.map('Toggle.Treeview',background=[('selected','#315b76')],foreground=[('selected','#ffffff')])
        for c,label,w in zip(cols,('Slot','Profile','Layer','Physical key','Toggle Keycode','Last read latch'),(50,65,55,190,220,125)):
            self.tree.heading(c,text=label);self.tree.column(c,width=w,minwidth=40,stretch=c in ('physical','key'),anchor='w')
        self.tree.tag_configure('latched',foreground='#91e6cd');sb=ttk.Scrollbar(table,orient='vertical',command=self.tree.yview);self.tree.configure(yscrollcommand=sb.set);sb.pack(side='right',fill='y');self.tree.pack(fill='both',expand=True);self.tree.bind('<<TreeviewSelect>>',self.selected)
        footer=ttk.Frame(self.win,padding=(18,10));footer.pack(fill='x');row=ttk.Frame(footer);row.pack(fill='x')
        ttk.Label(row,textvariable=self.latch,foreground='#91e6cd',font=('Segoe UI',11,'bold')).pack(side='left');self.button(row,'Release all latched keys',self.release_all,True)
        ttk.Label(footer,textvariable=self.live,foreground='#91e6cd').pack(anchor='w',pady=3);ttk.Label(footer,text='Release All affects RAM only; saved settings are retained. Release latches before DFU. Power-up starts OFF.',foreground=app.SUB,wraplength=980).pack(anchor='w');ttk.Label(footer,textvariable=self.status,foreground=app.SUB,wraplength=980).pack(anchor='w',pady=4)
        self.refresh();self.use_main();self.sync()
    def box(self,row,var,values,w,readonly=False):
        state='readonly' if readonly else 'normal';b=ttk.Combobox(row,textvariable=var,values=values,width=w,state=state);b.pack(side='left',padx=5);self.widgets.append((b,state));return b
    def button(self,row,text,command,accent=False):
        b=ttk.Button(row,text=text,command=command,style='Accent.TButton' if accent else 'TButton');b.pack(side='left',padx=4);self.widgets.append((b,'normal'));return b
    def sync(self):
        enabled=self.app.connected and not self.app.busy and self.app.tg_supported and not self.app.dfu_locked()
        for w,state in self.widgets:w.configure(state=state if enabled else 'disabled')
        if not self.app.connected:self.status.set('Disconnected - reconnect and Read all.');self.latch.set('Slot latch: --')
    def submit(self,kind,*args):self.app.job(kind,*args)
    def close(self):
        if self.app.busy:return
        self.app.worker.jobs.put(('tg_unwatch',()));self.app.tg_page=None;self.win.destroy()
    def refresh(self):
        children=self.tree.get_children()
        if children:self.tree.delete(*children)
        for i in sorted(self.app.tg_cache):self.refresh_slot(i)
    def refresh_slot(self,i):
        cfg,active=self.app.tg_cache.get(i,(TG_EMPTY,False));iid=str(i)
        if cfg==TG_EMPTY:
            if self.tree.exists(iid):self.tree.delete(iid)
        else:
            p,l,r,s,k=tg_fields(cfg);name=SOCD_KEY_LABELS[(r,s)];v=(i,p,l,name,f'{k:04X} {action_name(k)}','ON / held' if active else 'OFF')
            if self.tree.exists(iid):self.tree.item(iid,values=v,tags=('latched',) if active else ())
            else:self.tree.insert('','end',iid=iid,values=v,tags=('latched',) if active else ())
        if str(i)==self.slot.get():self.latch.set('Slot latch: '+('ON / HELD' if active else 'OFF' if cfg!=TG_EMPTY else 'EMPTY'))
    def load_slot(self,i):
        self.slot.set(str(i));cfg,active=self.app.tg_cache.get(i,(TG_EMPTY,False));self.refresh_slot(i);self.app.worker.jobs.put(('tg_watch',(i,)))
        if cfg==TG_EMPTY:self.status.set(f'Slot {i} empty. Choose a trigger and keycode, then Set / Save.');return
        p,l,r,s,k=tg_fields(cfg);self.profile.set(str(p));self.layer.set(str(l));self.pos.set(SOCD_KEY_LABELS[(r,s)]);self.key.set(f'{k:04X}  {action_name(k)}');self.status.set(f'Slot {i}: saved device binding.')
    def selected(self,event=None):
        ids=self.tree.selection()
        if ids and not self.app.busy:self.load_slot(int(ids[0]))
    def new_slot(self):
        for i in range(TG_COUNT):
            if self.app.tg_cache.get(i,(TG_EMPTY,False))[0]==TG_EMPTY:self.load_slot(i);return True
        self.status.set('All 128 slots used. Clear or select a slot to replace.');return False
    def use_main(self):
        p,l=self.app.view;pos=self.app.selected if self.app.selected in PHYSICAL else (1,3)
        for i,(e,_) in self.app.tg_cache.items():
            if e[:4]==bytes((p,l,*pos)):self.load_slot(i);return
        if self.new_slot():self.profile.set(str(p));self.layer.set(str(l));self.pos.set(SOCD_KEY_LABELS[pos]);self.status.set('Set Toggle output keycode, then Set / Save. Original remap is retained underneath.')
    def save(self):
        try:
            i=int(self.slot.get());p=int(self.profile.get());l=int(self.layer.get());r,s=SOCD_LABEL_POS[self.pos.get()];k=tg_key_value(self.key.get());cfg=tg_entry(p,l,r,s,k);old=self.app.tg_cache.get(i,(TG_EMPTY,False))[0]
            if old!=TG_EMPTY and old[:4]!=cfg[:4] and not messagebox.askyesno('Replace binding',f'Replace existing slot {i}? Original Remap is not changed.',parent=self.win):return
            self.submit('tg_set',i,cfg)
        except (KeyError,ValueError,OverflowError) as e:messagebox.showerror('Toggle Key A',str(e),parent=self.win)
    def clear(self):
        i=int(self.slot.get())
        if messagebox.askyesno('Clear Toggle Key',f'Clear slot {i}, release its latch and restore its original Remap?',parent=self.win):self.submit('tg_clear',i)
    def clear_all(self):
        if messagebox.askyesno('Clear all Toggle Key','Clear all 128 Toggle bindings and release their latches? Other settings remain.',parent=self.win):self.submit('tg_clear',255)
    def release_all(self):self.submit('tg_release')
    def info(self,d):self.live.set(f'{d["count"]}/128 saved  |  {d["active"]} active  |  ON edges {d["on"]}  OFF edges {d["off"]}  |  Storage {"ready" if d["ready"] else "busy"}')


class RGBPage:
    """Bench RGB: legacy single pixel, bounded static frame and sequential scan."""
    def __init__(self,app):
        self.app=app;self.win=tk.Toplevel(app.root);self.win.title('RGB Lighting - '+VERSION);self.win.configure(bg=app.BG)
        self.win.geometry(f'{min(990,self.win.winfo_screenwidth()-70)}x{min(690,self.win.winfo_screenheight()-90)}')
        self.win.minsize(min(760,self.win.winfo_screenwidth()-40),min(560,self.win.winfo_screenheight()-60));self.win.protocol('WM_DELETE_WINDOW',self.close)
        self.chip=tk.StringVar(value=RGB_CHIPS[0]);self.pixel=tk.StringVar();self.r=tk.StringVar(value='255');self.g=tk.StringVar(value='0');self.b=tk.StringVar(value='0')
        self.status=tk.StringVar(value='Read status, then Probe I2C.');self.live=tk.StringVar(value='RGB status --');self.wire=tk.StringVar(value='ACK --');self.coord=tk.StringVar();self.widgets=[];self.static_widgets=[];self.multi_widgets=[];self.last=None;self.closing=False
        self.multi_chip=tk.StringVar(value=RGB_CHIPS[0]);self.multi_count=tk.StringVar(value='1');self.multi_scaled=tk.BooleanVar(value=True);self.multi_text=tk.StringVar();self.scope=tk.StringVar(value=RGB_SCOPES[0]);self.brightness=tk.StringVar(value='10');self.dwell=tk.StringVar(value='500');self.scan_colors=tk.StringVar(value='Selected RGB');self.scan_text=tk.StringVar(value='Not started');self.scope_text=tk.StringVar();self.limit_text=tk.StringVar();self.cancel=threading.Event();self.operation=None
        top=ttk.Frame(self.win,padding=(18,12,18,6));top.pack(fill='x')
        ttk.Label(top,text='RGB LIGHTING',font=('Segoe UI',23,'bold')).pack(anchor='w')
        ttk.Label(top,text='CHROMA | Persistent FX & Multi-Ripple (FW 0.2.5.25 compatible)',foreground=app.SUB).pack(anchor='w',pady=(2,8))
        ttk.Label(top,textvariable=self.live,font=('Segoe UI',12,'bold'),foreground='#91e6cd').pack(anchor='w')
        ttk.Label(top,textvariable=self.wire,foreground=app.SUB,wraplength=900).pack(anchor='w',pady=(3,6))
        row=ttk.Frame(top);row.pack(fill='x');self.button(row,'Get status',lambda:app.job('rgb_info'));self.button(row,'Probe I2C',lambda:app.job('rgb_probe'),True)
        self.stop_btn=ttk.Button(row,text='Stop / All Off',command=self.stop);self.stop_btn.pack(side='left',padx=5)
        ttk.Separator(self.win).pack(fill='x',padx=18)
        # Footer is packed before the expanding content so it cannot be clipped.
        foot=ttk.Frame(self.win,padding=(18,4,18,10));foot.pack(fill='x',side='bottom');ttk.Separator(foot).pack(fill='x',pady=(0,5));self.footer_label=ttk.Label(foot,textvariable=self.status,foreground=app.SUB,wraplength=900,justify='left');self.footer_label.pack(anchor='w')
        body=ttk.Frame(self.win,padding=(18,8));body.pack(fill='both',expand=True)
        ttk.Label(body,text='COLOR / PWM 0-255',font=('Segoe UI',11,'bold')).pack(anchor='w',pady=(0,4))
        row=ttk.Frame(body);row.pack(fill='x')
        for name,v in [('R',self.r),('G',self.g),('B',self.b)]:
            ttk.Label(row,text=name).pack(side='left',padx=(4,2));entry=ttk.Spinbox(row,from_=0,to=255,width=5,textvariable=v);entry.pack(side='left',padx=(0,6));self.widgets.append((entry,'normal'))
        self.swatch=tk.Label(row,bg='#ff0000',width=6,relief='solid');self.swatch.pack(side='left',padx=8)
        row=ttk.Frame(body);row.pack(fill='x',pady=(5,6))
        for title,color in [('Red',(255,0,0)),('Green',(0,255,0)),('Blue',(0,0,255)),('White',(255,255,255))]:self.button(row,title,lambda color=color:self.preset(color))
        self.tabs=ttk.Notebook(body);self.tabs.pack(fill='both',expand=True)
        single=ttk.Frame(self.tabs,padding=10);stage=ttk.Frame(self.tabs,padding=10);multi=ttk.Frame(self.tabs,padding=10)
        self.tabs.add(single,text='Single LED');self.tabs.add(stage,text='Static / Mapping Test');self.tabs.add(multi,text='Multi-LED Diagnostic')
        self.fx_tab=ttk.Frame(self.tabs,padding=10);self.tabs.add(self.fx_tab,text="RGB Effect Engine")
        # Scrollable FX form so every control remains accessible at small window sizes/DPI.
        fx_scroll=ttk.Scrollbar(self.fx_tab,orient='vertical');fx_scroll.pack(side='right',fill='y')
        fx_canvas=tk.Canvas(self.fx_tab,bg=app.BG,highlightthickness=0,yscrollcommand=fx_scroll.set);fx_canvas.pack(side='left',fill='both',expand=True);fx_scroll.configure(command=fx_canvas.yview)
        self.fx_body=ttk.Frame(fx_canvas);fx_window=fx_canvas.create_window((0,0),window=self.fx_body,anchor='nw')
        self.fx_body.bind('<Configure>',lambda e:fx_canvas.configure(scrollregion=fx_canvas.bbox('all')))
        fx_canvas.bind('<Configure>',lambda e:fx_canvas.itemconfigure(fx_window,width=e.width))
        self.build_fx(self.fx_body)
        self.single_tab=single
        self.map_tab=ttk.Frame(self.tabs,padding=10);self.tabs.add(self.map_tab,text='Physical Mapping');self.build_physical_map(self.map_tab)
        self.tabs.select(stage)
        ttk.Label(single,text='SELECT PHYSICAL LED POSITION',font=('Segoe UI',11,'bold')).pack(anchor='w',pady=(0,5))
        self.chip_box=ttk.Combobox(single,textvariable=self.chip,values=RGB_CHIPS,state='readonly',width=50);self.chip_box.pack(fill='x');self.widgets.append((self.chip_box,'readonly'));self.chip_box.bind('<<ComboboxSelected>>',self.choose_chip)
        self.pixel_box=ttk.Combobox(single,textvariable=self.pixel,state='readonly',width=60);self.pixel_box.pack(fill='x',pady=(5,0));self.widgets.append((self.pixel_box,'readonly'));self.pixel_box.bind('<<ComboboxSelected>>',lambda e:self.show_coord())
        ttk.Label(single,textvariable=self.coord,foreground=app.SUB).pack(anchor='w',pady=(4,6));self.choose_chip()
        row=ttk.Frame(single);row.pack(fill='x');self.button(row,'Light selected LED',self.light,True)
        ttk.Label(single,text='One triplet, GCC from device status, 15-second auto-off. U16 Logo2/NC and mixed Mic mute/Logo4 need individual visual checks.',foreground=app.SUB,wraplength=880,justify='left').pack(anchor='w',pady=(6,0))
        ttk.Label(stage,text='1  STATIC COLOR / ZONE',font=('Segoe UI',11,'bold')).pack(anchor='w',pady=(0,4))
        row=ttk.Frame(stage);row.pack(fill='x');box=ttk.Combobox(row,textvariable=self.scope,values=RGB_SCOPES,state='readonly',width=29);box.pack(side='left');self.widgets.append((box,'readonly'));box.bind('<<ComboboxSelected>>',lambda e:self.refresh_scope());ttk.Label(row,textvariable=self.scope_text,foreground=app.SUB).pack(side='left',padx=8)
        row=ttk.Frame(stage);row.pack(fill='x',pady=(5,0));ttk.Label(row,text='Brightness (%)').pack(side='left');entry=ttk.Spinbox(row,from_=0,to=RGB_STATIC_MAX,textvariable=self.brightness,width=5);entry.pack(side='left',padx=5);self.static_widgets.append((entry,'normal'));self.static_pct_entry=entry;self.cap_text=tk.StringVar(value='Read status | GCC --');ttk.Label(row,textvariable=self.cap_text,foreground=app.SUB).pack(side='left',padx=5);btn=self.button(row,'Apply static RGB',self.apply_static,True);self.widgets.pop();self.static_widgets.append((btn,'normal'))
        ttk.Label(stage,textvariable=self.limit_text,foreground=app.SUB,wraplength=880).pack(anchor='w',pady=(3,5))
        ttk.Separator(stage).pack(fill='x',pady=4)
        ttk.Label(stage,text='2  AUTOMATIC LED MAPPING TEST',font=('Segoe UI',11,'bold')).pack(anchor='w',pady=(2,4))
        row=ttk.Frame(stage);row.pack(fill='x');box=ttk.Combobox(row,textvariable=self.scan_colors,values=('Selected RGB','R / G / B per LED'),width=19,state='readonly');box.pack(side='left');self.widgets.append((box,'readonly'));ttk.Label(row,text='Dwell (ms)').pack(side='left',padx=(8,3));entry=ttk.Spinbox(row,from_=200,to=2000,increment=100,width=6,textvariable=self.dwell);entry.pack(side='left');self.widgets.append((entry,'normal'));btn=self.button(row,'Start mapping test',self.start_scan,True)
        self.scan_pb=ttk.Progressbar(stage,mode='determinate',maximum=100);self.scan_pb.pack(fill='x',pady=(6,3));ttk.Label(stage,textvariable=self.scan_text,foreground=app.SUB,wraplength=880).pack(anchor='w')
        ttk.Label(stage,text='US mapped positions only; NC/mixed U16 positions and wrist U20 excluded. Hold no keys during programming. Static auto-off: 60 s.',foreground='#f5bc55',wraplength=880,justify='left').pack(anchor='w',pady=(4,0))
        ttk.Label(multi,text='MATCHED PWM / MULTI-LED DIAGNOSTIC',font=('Segoe UI',11,'bold')).pack(anchor='w',pady=(0,5))
        box=ttk.Combobox(multi,textvariable=self.multi_chip,values=RGB_CHIPS,state='readonly');box.pack(fill='x');self.multi_widgets.append((box,'readonly'))
        row=ttk.Frame(multi);row.pack(fill='x',pady=(6,0));ttk.Label(row,text='Simultaneous positions').pack(side='left');box=ttk.Combobox(row,textvariable=self.multi_count,values=tuple(map(str,RGB_MULTI_COUNTS)),state='readonly',width=5);box.pack(side='left',padx=8);self.multi_widgets.append((box,'readonly'))
        box=ttk.Checkbutton(multi,text='Use effective Static PWM (brightness from Static tab)',variable=self.multi_scaled,command=self.preview);box.pack(anchor='w',pady=(5,2));self.multi_widgets.append((box,'normal'))
        ttk.Label(multi,textvariable=self.multi_text,foreground=app.SUB,wraplength=880,justify='left').pack(anchor='w',pady=(3,5))
        row=ttk.Frame(multi);row.pack(fill='x');btn=self.button(row,'Light diagnostic positions',self.apply_multi,True);self.widgets.pop();self.multi_widgets.append((btn,'normal'))
        ttk.Label(multi,text='Start with 1 position at the same PWM as Static, then 2 / 4 / 8 / 16. Uncheck to use raw PWM from the top controls (e.g. 255). One driver only; first mapped positions in group/SW order. GCC from device status, 15-second auto-off. Verify light by eye and measure current.',foreground=app.AMBER,wraplength=880,justify='left').pack(anchor='w',pady=(6,0))
        for v in (self.r,self.g,self.b,self.brightness,self.multi_chip,self.multi_count):v.trace_add('write',lambda *args:self.preview())
        def rewrap(event):
            if event.widget is self.win:
                for parent in (top,body,foot,single,stage,multi,self.fx_body,self.key_body):
                    for w in parent.winfo_children():
                        if isinstance(w,ttk.Label) and int(w.cget('wraplength') or 0)>0:w.configure(wraplength=max(200,event.width-90))
        self.win.bind('<Configure>',rewrap,add='+')
        self.refresh_scope();self.preview();self.sync()
    def button(self,row,title,fn,accent=False):
        b=ttk.Button(row,text=title,command=fn,style='Accent.TButton' if accent else 'TButton');b.pack(side='left',padx=(0,5));self.widgets.append((b,'normal'));return b
    def build_fx(self,tab):
        self.fx_widgets=[];self.fx_last=None;self.fx_mode=tk.StringVar(value=FX_MODES[4]);self.fx_scope=tk.StringVar(value=RGB_SCOPES[0]);self.fx_pct=tk.StringVar(value='80');self.fx_period=tk.StringVar(value='8000');self.fx_fps=tk.StringVar(value='30');self.fx_fast=tk.BooleanVar(value=True)
        self.fx_pixel_var=tk.StringVar(value=next(label for label,pixel in FX_PIXELS.items() if pixel==(0,4,1)));self.fx_key=tk.StringVar(value=SOCD_KEY_LABELS[(0,0)]);self.fx_x=tk.StringVar(value='2');self.fx_y=tk.StringVar(value='2');self.fx_status=tk.StringVar(value='Read FX01 status. Boot default: Rainbow Wave 80%, 8000 ms, 400 kHz.')
        self.fx_stats=tk.StringVar(value='Frames -- | Frame time -- | Overruns --');self.fx_ack=tk.StringVar(value='Custom pixels/bindings are RAM until Save All; v0.2.5.27 supports readback.')
        def row():
            f=ttk.Frame(tab);f.pack(fill='x',pady=3);return f
        def combo(parent,var,vals,width):
            w=ttk.Combobox(parent,textvariable=var,values=vals,width=width,state='readonly');w.pack(side='left',padx=(4,8));self.fx_widgets.append((w,'readonly'));return w
        def spin(parent,label,var,lo,hi,step=1,width=5):
            ttk.Label(parent,text=label).pack(side='left');w=ttk.Spinbox(parent,textvariable=var,from_=lo,to=hi,increment=step,width=width);w.pack(side='left',padx=(4,8));self.fx_widgets.append((w,'normal'));return w
        def btn(parent,label,fn,accent=False):
            w=ttk.Button(parent,text=label,command=fn,style='Accent.TButton' if accent else 'TButton');w.pack(side='left',padx=(0,6));self.fx_widgets.append((w,'normal'));return w
        ttk.Label(tab,text='FAST RGB / EFFECT ENGINE',font=('Segoe UI',11,'bold')).pack(anchor='w')
        self.rgb_profile_text=tk.StringVar(value='RGB Profile: read device settings')
        self.lighting_text=tk.StringVar(value='Read RGB settings')
        self.rgb_profile_select=tk.StringVar(value='1');f=row()
        ttk.Label(f,textvariable=self.rgb_profile_text,foreground='#91e6cd').pack(side='left',padx=(0,8))
        self.profile_box=ttk.Combobox(f,textvariable=self.rgb_profile_select,values=('1','2','3'),state='disabled',width=4);self.profile_box.pack(side='left')
        self.profile_box.bind('<<ComboboxSelected>>',self.select_rgb_profile)
        self.profile_note=ttk.Label(tab,text='Apply / Update saves the active Profile on v29+. Unapplied edits are not retained.',foreground=self.app.SUB);self.profile_note.pack(anchor='w')
        f=row();combo(f,self.fx_mode,FX_MODES,20);combo(f,self.fx_scope,RGB_SCOPES,30)
        f=row();self.fx_pct_entry=spin(f,'Brightness %',self.fx_pct,0,100);spin(f,'Period ms',self.fx_period,250,10000,250,6);spin(f,'Target FPS',self.fx_fps,1,30)
        f=row();w=ttk.Checkbutton(f,text='400 kHz I2C (bench only)',variable=self.fx_fast);w.pack(side='left',padx=(0,10));self.fx_widgets.append((w,'normal'));btn(f,'Apply / Update',self.apply_fx,True);btn(f,'FX status',lambda:self.app.job('fx_info'))
        ttk.Label(tab,textvariable=self.fx_status,foreground='#91e6cd',wraplength=880).pack(anchor='w',pady=(3,0));ttk.Label(tab,textvariable=self.fx_stats,foreground=self.app.SUB,wraplength=880).pack(anchor='w')
        ttk.Label(tab,textvariable=self.lighting_text,wraplength=850,foreground=self.app.SUB).pack(anchor='w',pady=3)
        self.power_last=None;self.power_widgets=[];self.fx_loaded=False
        self.keypress_last=None;self.lighting_last=None;self.dual_widgets=[]
        self.wave_dir=tk.StringVar(value='Left to Right');self.standby_timeout=tk.StringVar(value='60')
        self.standby_pct=tk.StringVar(value='15');self.fade_down=tk.StringVar(value='1000');self.fade_up=tk.StringVar(value='300')
        self.power_text=tk.StringVar(value='RGB power settings require firmware v0.2.5.26.')
        f=row();ttk.Label(f,text='Wave Direction').pack(side='left')
        d=ttk.Combobox(f,textvariable=self.wave_dir,values=('Left to Right','Right to Left'),state='readonly',width=18);d.pack(side='left',padx=5);self.power_widgets.append((d,'readonly'))
        d.bind('<<ComboboxSelected>>',lambda e:self.apply_power(False,True))
        standby_tab=ttk.Frame(self.tabs,padding=10);self.tabs.add(standby_tab,text='Auto Standby')
        f=ttk.Frame(standby_tab);f.pack(fill='x',pady=5)
        for label,var,lo,hi in (('Idle sec (0=Off)',self.standby_timeout,0,3600),('Standby %',self.standby_pct,0,100),('Fade down ms',self.fade_down,100,5000),('Fade up ms',self.fade_up,100,5000)):
            ttk.Label(f,text=label).pack(side='left');d=ttk.Spinbox(f,textvariable=var,from_=lo,to=hi,width=6);d.pack(side='left',padx=4);self.power_widgets.append((d,'normal'))
        f=ttk.Frame(standby_tab);f.pack(fill='x',pady=5)
        for label,fn in (('Get settings',lambda:self.app.job('fx_power')),('Apply settings',lambda:self.apply_power(False)),('Save settings',lambda:self.apply_power(True)),('Restore defaults',self.power_defaults)):
            d=ttk.Button(f,text=label,command=fn);d.pack(side='left',padx=4);self.power_widgets.append((d,'normal'))
        ttk.Label(standby_tab,textvariable=self.power_text,wraplength=850,justify='left').pack(anchor='w')
        ttk.Label(standby_tab,text='v29: standby is shared across all profiles; direction is per profile. Save writes shared standby and active profile. Older FW uses global RGB settings.',wraplength=850,justify='left').pack(anchor='w',pady=8)
        lock_tab=ttk.Frame(self.tabs,padding=10);self.tabs.add(lock_tab,text='PC Lock LEDs')
        self.lock_palette=('Red','Green','Blue','Purple','White')
        self.lock_profile=tk.StringVar(value='1')
        self.lock_vars=[tk.StringVar(value='White') for _ in range(3)]
        self.lock_loaded=None;self.lock_widgets=[]
        self.lock_text=tk.StringVar(value='Select a profile and read its stored colors before saving.')
        f=ttk.Frame(lock_tab);f.pack(fill='x',pady=8)
        ttk.Label(f,text='Profile').pack(side='left')
        d=ttk.Combobox(f,textvariable=self.lock_profile,values=('1','2','3'),width=5,state='readonly');d.pack(side='left',padx=8)
        self.lock_widgets.append((d,'readonly'));d.bind('<<ComboboxSelected>>',self.lock_profile_changed)
        for name,var in zip(('Num Lock','Caps Lock','Scroll Lock'),self.lock_vars):
            f=ttk.Frame(lock_tab);f.pack(fill='x',pady=8)
            ttk.Label(f,text=name,width=16).pack(side='left')
            d=ttk.Combobox(f,textvariable=var,values=self.lock_palette,width=14,state='readonly');d.pack(side='left',padx=8);self.lock_widgets.append((d,'readonly'))
            ttk.Label(f,text='100% (fixed)').pack(side='left')
        f=ttk.Frame(lock_tab);f.pack(fill='x',pady=8)
        d=ttk.Button(f,text='Read profile',command=self.read_lock_colors);d.pack(side='left',padx=4);self.lock_widgets.append((d,'normal'))
        self.lock_save=ttk.Button(f,text='Apply & Save',command=self.save_lock_colors);self.lock_save.pack(side='left',padx=4)
        ttk.Label(lock_tab,textvariable=self.lock_text,wraplength=850).pack(anchor='w',pady=6)
        ttk.Label(lock_tab,text='Host HID state controls the remapped keys. Indicators override general effects and standby at 100% PWM; when unlocked, the current effect returns.',wraplength=850).pack(anchor='w')
        self.key_tab=ttk.Frame(self.tabs,padding=10);self.tabs.add(self.key_tab,text='Keypress Light')
        key_scroll=ttk.Scrollbar(self.key_tab,orient='vertical');key_scroll.pack(side='right',fill='y')
        key_canvas=tk.Canvas(self.key_tab,bg=self.app.BG,highlightthickness=0,yscrollcommand=key_scroll.set);key_canvas.pack(side='left',fill='both',expand=True);key_scroll.configure(command=key_canvas.yview)
        key_tab=ttk.Frame(key_canvas);key_window=key_canvas.create_window((0,0),window=key_tab,anchor='nw')
        key_tab.bind('<Configure>',lambda e:key_canvas.configure(scrollregion=key_canvas.bbox('all')))
        key_canvas.bind('<Configure>',lambda e:key_canvas.itemconfigure(key_window,width=e.width))
        self.key_body=key_tab
        f=ttk.Frame(key_tab);f.pack(fill='x',pady=(0,4))
        ttk.Label(f,textvariable=self.rgb_profile_text,foreground='#91e6cd').pack(side='left',padx=(0,8))
        self.key_profile_box=ttk.Combobox(f,textvariable=self.rgb_profile_select,values=('1','2','3'),state='disabled',width=4);self.key_profile_box.pack(side='left')
        self.key_profile_box.bind('<<ComboboxSelected>>',self.select_rgb_profile)
        self.keypress_enabled=tk.BooleanVar(value=True);self.keypress_mode=tk.StringVar(value='Reactive');self.keypress_speed=tk.StringVar(value='1.0×')
        self.keypress_color=[tk.StringVar(value='255') for _ in range(3)]
        self.keypress_text=tk.StringVar(value='Requires firmware v0.2.5.27')
        f=ttk.Frame(key_tab);f.pack(fill='x',pady=8)
        d=ttk.Checkbutton(f,text='Enable Keypress Light',variable=self.keypress_enabled);d.pack(side='left',padx=5);self.dual_widgets.append((d,'normal'))
        for label,var,vals in (('Mode',self.keypress_mode,KEYPRESS_MODES),('Playback Speed',self.keypress_speed,KEYPRESS_SPEEDS)):
            ttk.Label(f,text=label).pack(side='left',padx=5);d=ttk.Combobox(f,textvariable=var,values=vals,state='readonly',width=12);d.pack(side='left');self.dual_widgets.append((d,'readonly'))
        f=ttk.Frame(key_tab);f.pack(fill='x',pady=8)
        for name,var in zip(('R','G','B'),self.keypress_color):
            ttk.Label(f,text=name).pack(side='left',padx=4);d=ttk.Spinbox(f,textvariable=var,from_=0,to=255,width=5);d.pack(side='left');self.dual_widgets.append((d,'normal'))
        ttk.Label(f,text='Brightness: 80% (fixed)',foreground='#91e6cd').pack(side='left',padx=20)
        f=ttk.Frame(key_tab);f.pack(fill='x',pady=8)
        for label,fn in (('Get Settings',lambda:self.app.job('fx_lighting',0)),('Apply Keypress',self.apply_keypress),('Save Profile RGB Settings' if self.app.profile_supported else 'Save All RGB Settings',self.save_lighting),('Restore Profile Defaults' if self.app.profile_supported else 'Restore RGB Defaults',self.restore_lighting)):
            d=ttk.Button(f,text=label,command=fn);d.pack(side='left',padx=4);self.dual_widgets.append((d,'normal'))
        self.save_profiles_btn=ttk.Button(key_tab,text='Save All 3 Profiles',command=self.save_profiles);self.save_profiles_btn.pack(anchor='w',pady=4)
        ttk.Label(key_tab,textvariable=self.keypress_text,wraplength=850).pack(anchor='w',pady=6)
        ttk.Label(key_tab,textvariable=self.lighting_text,wraplength=850).pack(anchor='w',pady=6)
        ttk.Label(key_tab,text='v29+: Apply Keypress saves the active Profile. Save All 3 saves all applied RAM settings. Restore Profile keeps other profiles and shared standby. Older FW uses manual Save.',wraplength=850,justify='left').pack(anchor='w',pady=8)
        ttk.Separator(tab).pack(fill='x',pady=5)
        ttk.Label(tab,text='CUSTOM PIXEL / PHYSICAL KEY BINDING' ,font=('Segoe UI',11,'bold')).pack(anchor='w')
        f=row();combo(f,self.fx_pixel_var,tuple(FX_PIXELS),39);btn(f,'Set pixel RGB',self.set_fx_pixel);d=ttk.Button(f,text='Read pixel',command=lambda:self.app.job('fx_pixel_read',FX_PIXELS[self.fx_pixel_var.get()]));d.pack(side='left',padx=4);self.dual_widgets.append((d,'normal'))
        f=row();w=combo(f,self.fx_key,tuple(SOCD_LABEL_POS),23);w.bind('<<ComboboxSelected>>',self.fx_key_changed);spin(f,'X',self.fx_x,0,31,width=3);spin(f,'Y',self.fx_y,0,31,width=3)
        f=row();btn(f,'Bind key',self.bind_fx_key);btn(f,'Clear binding',lambda:self.bind_fx_key(True));ttk.Label(f,text='Select LED and matching physical key.',foreground=self.app.SUB).pack(side='left')
        ttk.Label(tab,textvariable=self.fx_ack,foreground=self.app.SUB,wraplength=880).pack(anchor='w')
        ttk.Label(tab,text='v0.2.5.25: continuous FX until Stop, USB link loss or safety shutdown; older FW retains 60 s. GCC 16 doubles nominal current vs GCC 8. High-load frames are PWM-limited. Multi-Ripple preserves earlier waves; start at 5%, measure current/rail/temperature. X/Y overrides only affect older FW. v0.2.5.26 switches clock between frames; older FW requires Stop.',foreground=self.app.AMBER,wraplength=880,justify='left').pack(anchor='w',pady=(3,0))
    def build_physical_map(self,tab):
        ttk.Label(tab,text='PCB TOP VIEW | GLOBAL X/Y | 162 POSITIONS',font=('Segoe UI',11,'bold')).pack(anchor='w')
        self.map_note=tk.StringVar(value='Select a position to inspect its electrical and physical coordinates.')
        self.map_canvas=tk.Canvas(tab,bg='#101a25',height=250,highlightthickness=0);self.map_canvas.pack(fill='both',expand=True,pady=6)
        ttk.Label(tab,textvariable=self.map_note,wraplength=850,justify='left').pack(anchor='w')
        row=ttk.Frame(tab);row.pack(fill='x',pady=4)
        ttk.Button(row,text='Select in Single LED',command=self.map_select_single).pack(side='left')
        ttk.Button(row,text='Select in Custom / Effect',command=self.map_select_fx).pack(side='left',padx=8)
        ttk.Label(row,text='U10 blue | U11 amber | U16 teal | excluded red',foreground=self.app.SUB).pack(side='left')
        self.map_selected=None;self.map_data=[];self.map_identity=''
        try:
            doc=load_physical_map();self.map_data=doc['positions']+doc['excluded'];self.map_identity=RGB_MAP_SHA256[:16]
            self.map_note.set('Map SHA256 '+self.map_identity+' | Select LED; verify physical light manually.')
        except (ValueError,OSError,KeyError) as e:self.map_note.set('Mapping unavailable: '+str(e))
        self.map_canvas.bind('<Configure>',lambda e:self.draw_physical_map())
        self.map_canvas.bind('<Button-1>',self.pick_physical_map)
    def draw_physical_map(self):
        c=self.map_canvas;c.delete('all');w=max(c.winfo_width(),1);h=max(c.winfo_height(),1)
        scale=max(0.001,min((w-32)/4095,(h-32)/1318));ox=(w-4095*scale)/2;oy=(h-1318*scale)/2
        self.map_transform=(scale,ox,oy);c.create_rectangle(ox,oy,ox+4095*scale,oy+1318*scale,outline='#8795a5')
        for p in self.map_data:
            x=ox+p['x']*scale;y=oy+p['y']*scale;rr=4.5 if p['type']=='KEY' else 5.5
            if p['status']=='EXCLUDED':c.create_line(x-5,y-5,x+5,y+5,fill='#f87171',width=2);c.create_line(x-5,y+5,x+5,y-5,fill='#f87171',width=2)
            else:c.create_oval(x-rr,y-rr,x+rr,y+rr,fill=('#60a5fa','#f5b94c','#2dd4bf')[p['chip']],outline='')
            if p is self.map_selected:c.create_oval(x-9,y-9,x+9,y+9,outline='white',width=2)
    def pick_physical_map(self,event):
        if not self.map_data or not hasattr(self,'map_transform'):return
        scale,ox,oy=self.map_transform
        p=min(self.map_data,key=lambda p:(ox+p['x']*scale-event.x)**2+(oy+p['y']*scale-event.y)**2)
        if (ox+p['x']*scale-event.x)**2+(oy+p['y']*scale-event.y)**2>18**2:return
        self.map_selected=p
        trigger=(f'R{p["matrix_r"]}/S{p["matrix_s"]} | {p["binding"]}' if p['binding'] else 'No default physical trigger')
        self.map_note.set(f'{p["name"]} | {p["refdes"]} | {p["driver"]} SW{p["sw"]} Group {p["group"]} | CS B/G/R {p["cs_b"]}/{p["cs_g"]}/{p["cs_r"]} | X/Y {p["x"]}/{p["y"]} | {trigger} | {p["status"]}')
        self.draw_physical_map()
    def map_select_single(self):
        p=self.map_selected
        if not p:return
        self.chip.set(RGB_CHIPS[p['chip']]);self.choose_chip()
        self.pixel.set(next(label for label,v in RGB_MAPS[p['chip']].items() if v==(p['sw'],p['group'])));self.show_coord();self.tabs.select(self.single_tab)
    def map_select_fx(self):
        p=self.map_selected
        if not p or p['status']!='ACTIVE':return
        self.fx_pixel_var.set(next(label for label,v in FX_PIXELS.items() if v==(p['chip'],p['sw'],p['group'])));self.tabs.select(self.fx_tab)
    def static_cap(self):return (self.last.get('cap') or 25) if self.last else 25
    def effect_cap(self):return self.fx_last.get('cap',25) if self.fx_last else 25
    def confirm_brightness(self,pct):
        if not self.last or not self.app.connected:raise ValueError('Get RGB status before changing brightness.')
        gcc=self.last['gcc']
        return pct*gcc<=100 or messagebox.askyesno('High brightness bench test',f'{pct}% PWM, GCC {gcc}. Confirm LED rail voltage, USB current budget and temperature were measured at lower brightness. Increase in steps; stop if abnormal. Continue?',parent=self.win)
    def apply_keypress(self):
        try:
            a=keypress_args(self.keypress_enabled.get(),KEYPRESS_MODES.index(self.keypress_mode.get())+1,KEYPRESS_SPEEDS.index(self.keypress_speed.get()),tuple(int(v.get()) for v in self.keypress_color))
            self.app.job('fx_keypress',a)
        except ValueError as e:messagebox.showerror('Keypress Light',str(e),parent=self.win)
    def lock_profile_changed(self,event=None):
        self.lock_loaded=None
        self.read_lock_colors()
    def read_lock_colors(self):
        self.app.job('lock_colors',int(self.lock_profile.get()))
    def save_lock_colors(self):
        p=int(self.lock_profile.get())
        if self.lock_loaded!=p:return
        self.app.job('lock_colors',p,tuple(self.lock_palette.index(v.get()) for v in self.lock_vars))
    def show_lock_colors(self,data):
        p,colors,mask,controller=data
        if p!=int(self.lock_profile.get()):return
        self.lock_loaded=p
        for v,c in zip(self.lock_vars,colors):v.set(self.lock_palette[c])
        state=' / '.join(f'{name}: '+('ON' if mask&(1<<i) else 'OFF') for i,name in enumerate(('Num','Caps','Scroll')))
        source={0:'Not supported by firmware',1:'Keyboard',2:'Windows Dynamic Lighting'}.get(controller,'Unknown')
        self.lock_text.set(f'Profile {p} stored colors verified | {state} | RGB source: {source} | Lock override: 100% (last read)')
        self.sync()
    def select_rgb_profile(self,event=None):
        if not self.app.profile_supported or self.app.busy:return
        self.app.job('switch',int(self.rgb_profile_select.get()),(self.app.last_active or {}).get('forced',AUTO))
    def save_lighting(self):
        title=f'Save Profile {self.lighting_last["profile"]} RGB Settings' if self.app.profile_supported and self.lighting_last else 'Save All RGB Settings'
        if messagebox.askyesno(title,'Save currently applied device settings (not un-applied UI edits)? Release all keys.',parent=self.win):self.app.job('fx_lighting',1)
    def save_profiles(self):
        if messagebox.askyesno('Save All 3 Profiles','Save all three applied RAM profiles and shared standby? Release all keys.',parent=self.win):self.app.job('fx_lighting',3)
    def restore_lighting(self):
        title=f'Restore Profile {self.lighting_last["profile"]} Defaults' if self.app.profile_supported and self.lighting_last else 'Restore RGB Defaults'
        if messagebox.askyesno(title,'Replace selected profile RGB settings with defaults? Other profiles and keymaps are unchanged on v29.',parent=self.win):self.app.job('fx_lighting',2)
    def show_keypress(self,d):
        a=d['args'];reload=self.keypress_last is None or d.get('reload');self.keypress_last=d
        if reload and not d['rc']:
            self.keypress_enabled.set(bool(a[0]));self.keypress_mode.set(KEYPRESS_MODES[a[1]-1]);self.keypress_speed.set(KEYPRESS_SPEEDS[a[2]])
            for v,x in zip(self.keypress_color,a[3:]):v.set(str(x))
        self.keypress_text.set(f'{"Enabled" if a[0] else "Disabled"} | {KEYPRESS_MODES[a[1]-1]} | {KEYPRESS_SPEEDS[a[2]]} | RGB {a[3:]} | 80% fixed | Active {d["active"]} | Dropped {d["drops"]}')
        self.sync()
    def show_lighting(self,d):
        changed=self.lighting_last is not None and (self.lighting_last['profile'],self.lighting_last['revision'])!=(d['profile'],d['revision'])
        reload=self.lighting_last is None or d.get('reload') or changed;self.lighting_last=d
        if d['profile']:
            self.rgb_profile_select.set(str(d['profile']));self.rgb_profile_text.set(f'Active RGB Profile {d["profile"]}')
            if changed:self.fx_ack.set('Profile changed; read selected pixel before editing. Unapplied UI edits discarded.')
        else:self.rgb_profile_text.set('Global RGB settings (legacy firmware)')
        if reload and not d['rc']:
            mode,scope,pct,r,g,b,lo,hi,fast,fps=d['args'];self.fx_loaded=True
            self.fx_mode.set(FX_MODES[mode if d['enabled'] else 0]);self.fx_scope.set(RGB_SCOPES[RGB_SCOPE_MASK.index(scope)] if scope in RGB_SCOPE_MASK else RGB_SCOPES[0]);self.fx_pct.set(str(pct));self.fx_period.set(str(lo|(hi<<8)));self.fx_fps.set(str(fps));self.fx_fast.set(bool(fast))
            for var,x in zip((self.r,self.g,self.b),(r,g,b)):var.set(str(x))
        prefix=f'P{d["profile"]} | ' if d['profile'] else ''
        suffix=(' | '+ ' / '.join(f'P{i+1} '+('Saved' if d['saved_mask']&(1<<i) else 'RAM') for i in range(3))+' | Standby '+('Saved' if d['shared_saved'] else 'RAM')) if d['profile'] else ''
        self.lighting_text.set(prefix+('Saved / verified' if d['saved'] else 'RAM settings / not saved')+' | '+('RGB enabled' if d['enabled'] else 'RGB disabled')+suffix+f' | rc {d["rc"]}')
        self.sync()
    def show_pixel(self,d):
        self.fx_ack.set(f'Pixel {d["pixel"]} RGB {d["rgb"]} | binding {("Factory","Custom","Disabled")[d["binding"]]} {d["pos"]}')
    def power_defaults(self):
        self.standby_timeout.set('60');self.standby_pct.set('15');self.fade_down.set('1000');self.fade_up.set('300')
    def apply_power(self,save=False,direction_only=False):
        try:
            if direction_only:
                if not self.power_last:raise ValueError('Read power settings first.')
                p=self.power_last;values=(p['timeout'],p['pct'],p['down'],p['up'])
            else:values=tuple(int(v.get()) for v in (self.standby_timeout,self.standby_pct,self.fade_down,self.fade_up))
            self.app.job('fx_power',power_args(int(self.wave_dir.get()=='Right to Left'),*values,save))
        except ValueError as e:messagebox.showerror('RGB power',str(e),parent=self.win)
    def show_power(self,d):
        initial=self.power_last is None or d.get('reload',False);self.power_last=d
        if initial:
            self.wave_dir.set(('Left to Right','Right to Left')[d['reverse']])
            for var,key in ((self.standby_timeout,'timeout'),(self.standby_pct,'pct'),(self.fade_down,'down'),(self.fade_up,'up')):var.set(str(d[key]))
        self.power_text.set(f'{("Normal","Fading down","Standby","Waking")[d["state"]]} | Effective {d["effective"]:.1f}% before load limit | {d["timeout"]} s / {d["pct"]}% standby | {("RAM only","Saved")[d["saved"]]} | direction {("L -> R","R -> L")[d["reverse"]]}')
        self.fx_stats.set(f'Actual render FPS {d["fps"]:.2f} | Avg {d["avg"]:.1f} ms | Max {d["maximum"]} ms | {400 if d["fast"] else 100} kHz | {("Normal","Fade down","Standby","Wake")[d["state"]]} {d["effective"]:.1f}% | Load limited {d["limited"]}')
        self.sync()
    def fx_key_changed(self,event=None):
        pos=SOCD_LABEL_POS[self.fx_key.get()];tile=BY_POS[pos];self.fx_x.set(str(round(tile.x+tile.w/2)));self.fx_y.set(str(round(tile.y+tile.h/2)))
    def apply_fx(self):
        try:
            mode=FX_MODES.index(self.fx_mode.get())
            if not mode and not self.app.independent_supported:self.stop();return
            args=fx_args(mode,RGB_SCOPE_MASK[RGB_SCOPES.index(self.fx_scope.get())],int(self.fx_pct.get()),self.values(),int(self.fx_period.get()),int(self.fx_fast.get()),int(self.fx_fps.get()),self.effect_cap())
            if mode and not self.confirm_brightness(args[2]):return
            if args[8] and not (self.fx_last and self.fx_last['state']==2 and self.fx_last['fast']):
                if not messagebox.askyesno('400 kHz bench test','Confirm bus signal integrity and rail current were reviewed. Use 100 kHz first. Continue at 400 kHz?',parent=self.win):return
            if self.last and self.last['mode']!=3 and not self.last['dark']:raise ValueError('Stop / All Off before starting the effect engine.')
            self.app.job('fx_set',args)
        except (KeyError,ValueError) as e:messagebox.showerror('RGB Effect',str(e),parent=self.win)
    def set_fx_pixel(self):
        try:self.app.job('fx_pixel',FX_PIXELS[self.fx_pixel_var.get()],self.values())
        except (KeyError,ValueError) as e:messagebox.showerror('RGB Effect',str(e),parent=self.win)
    def bind_fx_key(self,clear=False):
        try:
            pixel=FX_PIXELS[self.fx_pixel_var.get()];pos=(255,255) if clear else SOCD_LABEL_POS[self.fx_key.get()];xy=(0,0) if clear else (int(self.fx_x.get()),int(self.fx_y.get()));fx_bind_args(pixel,pos,xy)
            self.app.job('fx_bind',pixel,pos,xy)
        except (KeyError,ValueError) as e:messagebox.showerror('RGB Effect',str(e),parent=self.win)
    def show_fx(self,d):
        if not self.fx_loaded and d['mode'] and d['scope']:
            self.fx_mode.set(FX_MODES[d['mode']]);self.fx_scope.set(RGB_SCOPES[RGB_SCOPE_MASK.index(d['scope'])] if d['scope'] in RGB_SCOPE_MASK else RGB_SCOPES[0]);self.fx_pct.set(str(d['pct']));self.fx_period.set(str(d['period']));self.fx_fps.set(str(d['fps']));self.fx_fast.set(bool(d['fast']));self.fx_loaded=True
        self.fx_last=d;self.fx_pct_entry.configure(to=self.effect_cap());self.fx_status.set(f'{FX_STATES[d["state"]]} | {FX_MODES[d["mode"]]} | {d["pct"]}% | {400 if d["fast"] else 100} kHz | Target {d["fps"]} FPS | rc {d["rc"]} / last {d["error"]}')
        self.fx_stats.set(f'Frames {d["frames"]} | Last render + I2C {d["ms"]} ms | Overruns {d["overruns"]} (render passes, not optical FPS)'+(' | Continuous; PWM may be load-limited' if self.last and self.last['gcc']==16 else ''))
        if d['error']:self.status.set(f'FX worker error {d["error"]}; inspect hardware. State: {FX_STATES[d["state"]]}.')
        self.sync()
    def choose_chip(self,event=None):
        i=RGB_CHIPS.index(self.chip.get());items=list(RGB_MAPS[i]);self.pixel_box.configure(values=items);self.pixel.set(items[0]);self.show_coord()
    def show_coord(self):
        i=RGB_CHIPS.index(self.chip.get());sw,g=RGB_MAPS[i][self.pixel.get()];self.coord.set(f'SW{sw} | Blue CS{3*g-2} / Green CS{3*g-1} / Red CS{3*g}')
    def selected_scope(self):return RGB_SCOPE_MASK[RGB_SCOPES.index(self.scope.get())]
    def refresh_scope(self):self.scope_text.set(f'{rgb_scope_count(self.selected_scope())} mapped positions')
    def values(self):
        v=tuple(int(x.get()) for x in (self.r,self.g,self.b))
        if any(not 0<=n<=255 for n in v):raise ValueError('PWM values must be 0 to 255.')
        return v
    def preview(self):
        try:
            v=self.values();self.swatch.configure(bg='#%02x%02x%02x'%v);pct=int(self.brightness.get())
            if 0<=pct<=self.static_cap():self.limit_text.set(f'Effective static PWM: {tuple((x*pct+50)//100 for x in v)} / 255. Measure rail current before raising limits.')
            else:self.limit_text.set(f'Brightness must be 0-{self.static_cap()}%.')
            chip=RGB_CHIPS.index(self.multi_chip.get());count=int(self.multi_count.get());raw=tuple((x*pct+50)//100 for x in v) if self.multi_scaled.get() and 0<=pct<=self.static_cap() else v
            labels=[label.split('   |')[0] for c,sw,g,label in RGB_SCAN if c==chip][:count]
            self.multi_text.set(f'PWM {raw} | {count} positions: '+', '.join(labels))
        except (ValueError,tk.TclError):self.limit_text.set('Enter valid RGB / brightness values.');self.multi_text.set('Enter valid RGB / brightness / count.')
    def preset(self,color):
        for v,n in zip((self.r,self.g,self.b),color):v.set(str(n))
    def light(self):
        try:
            i=RGB_CHIPS.index(self.chip.get());sw,g=RGB_MAPS[i][self.pixel.get()];v=self.values()
            if not any(v):self.app.job('rgb_off');return
            if not self.confirm_brightness((max(v)*100+254)//255):return
            self.app.job('rgb_pixel',i,sw,g,*v)
        except (ValueError,KeyError) as e:messagebox.showerror('RGB Lighting',str(e),parent=self.win)
    def apply_static(self):
        try:
            pct=int(self.brightness.get());v=self.values()
            if not 0<=pct<=self.static_cap():raise ValueError(f'Brightness must be 0-{self.static_cap()}%.')
            if pct==0 or not any(v):self.app.job('rgb_off');return
            args=rgb_static_args(self.selected_scope(),v,pct,self.static_cap())
            if self.last and self.last['gcc']==16 and rgb_static_load(args[0],v,pct)>RGB_LOAD_LIMIT:raise ValueError('Static diagnostic exceeds v25 LED load limit. Reduce brightness or select one zone. Use FX Static for automatic frame limiting.')
            if not self.confirm_brightness(pct):return
            if not self.app.rgb_static_supported:raise ValueError('Static needs firmware with RS01 capability.')
            self.cancel.clear();self.operation='rgb_static';self.app.job('rgb_static',args,self.cancel)
        except ValueError as e:messagebox.showerror('RGB Lighting',str(e),parent=self.win)
    def apply_multi(self):
        try:
            if not self.last or not self.last['multi']:raise ValueError('Update to Static RGB Fix and Get status first.')
            v=self.values();pct=int(self.brightness.get())
            if self.multi_scaled.get():
                if not 0<=pct<=self.static_cap():raise ValueError(f'Brightness must be 0-{self.static_cap()}%.')
                if not self.confirm_brightness(pct):return
                v=tuple((x*pct+50)//100 for x in v)
            elif any(v) and not self.confirm_brightness((max(v)*100+254)//255):return
            if not any(v):self.app.job('rgb_off');return
            args=rgb_multi_args(RGB_CHIPS.index(self.multi_chip.get()),int(self.multi_count.get()),v)
            self.cancel.clear();self.operation='rgb_multi';self.app.job('rgb_multi',args,self.cancel)
        except ValueError as e:messagebox.showerror('RGB Lighting',str(e),parent=self.win)
    def start_scan(self):
        try:
            scope=self.selected_scope();v=self.values();dwell=int(self.dwell.get());three=self.scan_colors.get()=='R / G / B per LED'
            if not 200<=dwell<=2000:raise ValueError('Dwell must be 200-2000 ms.')
            if not three and not any(v):raise ValueError('Choose a non-black test color.')
            if three:v=(255,0,0)
            if not self.confirm_brightness((max(v)*100+254)//255):return
            self.scan_pb['value']=0;self.scan_text.set('Starting sequential scan ...');self.cancel.clear();self.operation='rgb_scan';self.app.job('rgb_scan',scope,v,three,dwell,self.cancel)
        except ValueError as e:messagebox.showerror('RGB Lighting',str(e),parent=self.win)
    def scan_progress(self,p):
        done,total,label,rgb=p;self.scan_pb['value']=done*100/max(total,1);self.scan_text.set(f'{done}/{total} | {label} | RGB {rgb} - visually verify')
    def scan_result(self,p):
        done,total,cancelled=p;self.scan_pb['value']=done*100/max(total,1);self.scan_text.set(f'{"Stopped" if cancelled else "Sequence ended"}: {done}/{total} steps; Off readback OK. Visible LED checks are manual.')
    def show(self,d):
        self.last=d
        self.static_pct_entry.configure(to=self.static_cap());self.cap_text.set(f'0-{self.static_cap()}% cap | GCC {d["gcc"]}');self.preview()
        self.live.set(f'{RGB_STATES[d["state"]]} | {"Ready" if d["ready"] else "Unavailable"} | SDB {"LOW / off" if d["dark"] else "HIGH / not dark"} | GCC {d["gcc"]} | rc {d["error"]}')
        self.wire.set('I2C ACK: '+ '  |  '.join(f'0x{a:02X} {"ACK" if d["ack"]&(1<<i) else "--"}' for i,a in enumerate(RGB_ADDRESSES))+f'  |  U16: {"0x%02X"%d["media"] if d["media"] else "not resolved"}')
        if d['mode']==3:
            self.live.set(f'RGB Effect Engine owns I2C / SDB | GCC {d["gcc"]} | Use FX status for details')
            self.wire.set('Legacy probe fields are not live while FX owns the bus.')
            self.status.set('FX worker active or stopping. Physical light must be checked by eye.')
        elif d['lit'] and d['mode']==2:self.status.set(f'Multi-LED registers verified: {RGB_CHIPS[d["chip"]].split()[0]}, {d["count"]} positions, raw PWM {d["rgb"]}; off in {d["remaining"]/1000:.1f} s. Verify physical light.')
        elif d['lit'] and d['mode']==1:self.status.set(f'Static readback OK: {d["count"]} positions, RGB {d["rgb"]}, {d["brightness"]}% PWM; off in {d["remaining"]/1000:.1f} s. Verify physical light/current.')
        elif d['lit']:self.status.set(f'Device registers read back: {RGB_CHIPS[d["chip"]].split()[0]} SW{d["sw"]} group {d["group"]}; RGB {d["rgb"]}; off in {d["remaining"]/1000:.1f} s. Verify physical color by eye.')
        elif d['state']==5:self.status.set(f'Hardware test failed (rc {d["error"]}); inspect I2C / SDB. No claim of visible light.')
        elif d['busy']:self.status.set('Device '+RGB_STATES[d['state']].lower()+' ... release physical keys; static may take several seconds.')
        elif d['dark']:self.status.set('Output off. '+('All three expected I2C addresses responded.' if d['ack'] in (7,11) else 'Probe I2C before lighting.'))
        self.sync()
    def sync(self):
        if not self.app.connected:
            self.last=None;self.live.set('RGB status --');self.cap_text.set('Read status | GCC --')
        available=self.app.connected and self.app.rgb_supported and not self.app.dfu_locked();enabled=available and not self.app.busy
        for w,state in self.widgets:w.configure(state=state if enabled else 'disabled')
        for w,state in self.static_widgets:w.configure(state=state if enabled and self.app.rgb_static_supported else 'disabled')
        for w,state in self.multi_widgets:w.configure(state=state if enabled and self.last and self.last['multi'] else 'disabled')
        profile_ready=not self.app.profile_supported or (self.lighting_last is not None and self.lighting_last['profile'] in (1,2,3))
        lock_supported=self.app.fw.get().startswith('FW 0.3.') and tuple(int(x) for x in self.app.fw.get()[3:].split('.')) >= (0,3,0,23)
        for w,state in self.lock_widgets:w.configure(state=state if enabled and lock_supported else 'disabled')
        self.lock_save.configure(state='normal' if enabled and lock_supported and self.lock_loaded==int(self.lock_profile.get()) else 'disabled')
        if not lock_supported:self.lock_text.set('Requires firmware v0.3.0.23 or later.')
        fx_enabled=enabled and self.app.fx_supported and self.fx_last is not None and profile_ready
        for selector in (self.profile_box,self.key_profile_box):selector.configure(state='readonly' if enabled and self.app.profile_supported and profile_ready else 'disabled')
        self.save_profiles_btn.configure(state='normal' if enabled and self.app.profile_supported and profile_ready else 'disabled')
        for w,state in self.fx_widgets:w.configure(state=state if fx_enabled else 'disabled')
        for w,state in self.power_widgets:w.configure(state=state if enabled and self.power_last is not None else 'disabled')
        for w,state in self.dual_widgets:w.configure(state=state if enabled and self.keypress_last is not None and self.lighting_last is not None else 'disabled')
        if not self.app.connected:self.fx_last=None;self.power_last=None;self.keypress_last=None;self.lighting_last=None;self.fx_loaded=False;self.fx_status.set('Disconnected.')
        elif not self.app.fx_supported:self.fx_status.set('Requires firmware v0.2.5.22 or newer.')
        self.stop_btn.configure(state='normal' if available and (enabled or self.operation) else 'disabled')
        if not self.app.connected:self.status.set('Disconnected. Device times out light or disables at USB reset.')
        elif not self.app.rgb_supported:self.status.set('RGB capability unavailable on running firmware.')
        elif not self.app.rgb_static_supported and not self.app.busy:self.limit_text.set('Static requires RS01 firmware; legacy single LED and scan remain available.')
    def stop(self):
        if self.operation and self.app.busy:self.cancel.set();self.scan_text.set('Stop requested; completing current operation and switching Off.')
        elif not self.app.busy:self.app.job('rgb_off')
    def operation_done(self,task):
        if task in ('fx_pixel','fx_bind') and not self.app.status.get().startswith('ERROR'):
            self.fx_ack.set('Command acknowledged (RAM only). Confirm LED and key mapping physically.')
        if task not in ('rgb_static','rgb_multi','rgb_scan','rgb_off'):return
        if task==self.operation:
            cancelled=self.cancel.is_set();self.operation=None;self.sync()
            if (cancelled or self.closing) and self.app.connected and not self.app.dfu_locked():
                self.app.job('rgb_off');return
        if self.closing and task=='rgb_off':
            if self.last and self.last['dark'] and not self.app.status.get().startswith('ERROR'):self.finish_close()
            else:self.closing=False
    def close(self):
        if self.app.busy:
            if self.operation:self.closing=True;self.cancel.set()
            return
        if self.app.connected and self.last and self.last['gcc']==16 and self.last['mode']==3 and self.fx_last and self.fx_last['state'] in (1,2):
            if messagebox.askyesno('Keep RGB effect running?', 'Close this window and leave continuous FX running? Firmware Update (USB / BLE) pauses RGB automatically; use Stop / All Off only to intentionally turn lighting off.',parent=self.win):
                self.finish_close();return
        if self.app.connected and self.app.rgb_supported and not self.app.dfu_locked():
            self.closing=True;self.app.job('rgb_off')
        else:self.finish_close()
    def finish_close(self):
        self.app.worker.jobs.put(('rgb_watch',(False,)));self.app.rgb_page=None;self.win.destroy()


class App:
    # Single worker owns all HID traffic. Retire editor watches before DFU
    # preparation; never use RGBPage.close() for the updater handoff, since
    # normal RGB close may issue the persistent-intent Stop / All Off command.
    SETTINGS_PAGES=(('macro_page','Macro Settings','macro_unwatch',()),
                    ('socd_page','SOCD Settings','socd_unwatch',()),
                    ('mt_page','Mod Tap',None,()),
                    ('tg_page','Toggle Key A','tg_unwatch',()),
                    ('rgb_page','RGB Lighting','rgb_watch',(False,)))
    BG='#101b29'; PANEL='#192a3b'; IDLE='#263d52'; TEXT='#eff6fb'; SUB='#a7c0d1'; GREEN='#20b970'; AMBER='#f5bc55'; BLUE='#73c6fc'
    def __init__(self,root,demo=False):
        self.root=root;self.demo=demo;self.events=queue.Queue();self.worker=Worker(self.events,demo);self.worker.start()
        self.connected=False;self.diagnostic=False;self.diagnostic_lines=[];self.independent_supported=False;self.profile_supported=False;self.busy=False;self.dfu_opening=False;self.caps={};self.cache={};self.drafts={};self.view=(1,0);self.selected=None;self.socd_page=None;self.macro_page=None;self.dfu_page=None;self.dfu_state=None;self.dfu_version_ok=False;self.mt_page=None;self.mt_cache={};self.mt_supported=False;self.tg_page=None;self.tg_cache={};self.tg_supported=False;self.rgb_page=None;self.rgb_supported=False;self.rgb_static_supported=False;self.fx_supported=False
        self.nkro_state=None
        self.held=set();self.press_seen=set();self.tested=set();self.rot_tested=set();self.rot_flash={};self.enc_counts={};self.enc_base={};self.debug_drop=None
        self.loss=0;self.warning='';self.last_active={};self.rects={};self.redraw_job=None;self.snapshot_valid=False;self.test_mode=True
        root.title(f'nRF54LM20A Keyboard Test {VERSION}'+('  [DEMO - NO DEVICE]' if demo else ''))
        root.geometry(f'{min(1440,max(1000,root.winfo_screenwidth()-60))}x{min(850,max(620,root.winfo_screenheight()-90))}');root.minsize(min(1160,root.winfo_screenwidth()-30),min(680,root.winfo_screenheight()-60));root.configure(bg=self.BG)
        style=ttk.Style(root);style.theme_use('clam')
        style.configure('TFrame',background=self.BG);style.configure('TLabel',background=self.BG,foreground=self.TEXT,font=('Segoe UI',10))
        style.configure('TButton',font=('Segoe UI',10),padding=(8,6));style.configure('TCombobox',padding=3);style.configure('Accent.TButton',background='#087f75',foreground='white',font=('Segoe UI',10,'bold'))
        style.map('Accent.TButton',background=[('disabled','#52616b'),('active','#0da694')]);style.configure('Horizontal.TProgressbar',background='#20b970')
        self.fw=tk.StringVar(value='FW --');self.conn=tk.StringVar(value='Disconnected');self.live=tk.StringVar(value='Active --');self.storage=tk.StringVar(value='Storage --');self.test=tk.StringVar(value='0 / 124 keys  |  0 / 4 rotary directions');self.status=tk.StringVar(value='Connect one keyboard (195D:9000).');self.map_status=tk.StringVar(value='P1 / L0  |  not read');self.sel_text=tk.StringVar(value='Click a key to edit its mapping');self.counts_text=tk.StringVar(value='Encoder counters --');self.progress_text=tk.StringVar(value='');self.pvar=tk.StringVar(value='1');self.lvar=tk.StringVar(value='Auto');self.hexvar=tk.StringVar();self.actionvar=tk.StringVar()
        # Keep the status and progress footer visible at small window heights.
        # All rows take their natural height except the resizable keyboard canvas.
        main_tabs=ttk.Notebook(root);main_tabs.pack(fill='both',expand=True)
        keyboard=ttk.Frame(main_tabs);power=ttk.Frame(main_tabs);hosts=ttk.Frame(main_tabs)
        main_tabs.add(keyboard,text='Keyboard Test');main_tabs.add(power,text='Battery Recorder');main_tabs.add(hosts,text='BT Host Information')
        rf_tab=ttk.Frame(main_tabs);main_tabs.add(rf_tab,text='RF Dongle Information')
        self.rf_dongle_page=RFDonglePage(rf_tab,root,demo,self.rf_handoff,self.update_controls)
        self.init_bt_hosts(hosts)
        self.battery_recorder=BatteryRecorder(power,root,demo,lambda enabled,interval:self.worker.jobs.put(('power_watch',(enabled,interval))))
        main_tabs.bind('<<NotebookTabChanged>>',lambda _:self.worker.jobs.put(('battery_tab',(main_tabs.select()==str(power),))))
        keyboard.columnconfigure(0,weight=1)
        keyboard.rowconfigure(3,weight=1)
        top=ttk.Frame(keyboard,padding=(16,12,16,5));top.grid(row=0,column=0,sticky='ew')
        ttk.Label(top,text='KEYBOARD TEST',font=('Segoe UI',21,'bold')).pack(side='left');ttk.Label(top,text=VERSION,foreground=self.SUB,font=('Segoe UI',11)).pack(side='left',padx=10)
        ttk.Label(top,textvariable=self.fw,font=('Segoe UI',14,'bold'),foreground='#66dfbb').pack(side='right');ttk.Label(top,textvariable=self.conn,foreground=self.SUB).pack(side='right',padx=18)
        self.dfu_btn=ttk.Button(top,text='Firmware Update (USB / BLE)',command=self.open_dfu);self.dfu_btn.pack(side='right',padx=8)
        ttk.Label(top,text='Target:').pack(side='left',padx=(16,4))
        self.target_choice=tk.StringVar(value='Auto');self.target_box=ttk.Combobox(top,textvariable=self.target_choice,values=CONNECT_TARGETS,state='readonly',width=15);self.target_box.pack(side='left')
        self.transport_choice=tk.StringVar(value='USB')
        ttk.Label(top,text='Link:').pack(side='left',padx=(10,4))
        self.transport_box=ttk.Combobox(top,textvariable=self.transport_choice,values=('USB','BLE BT1','BLE BT2','BLE BT3','BLE BT4'),state='readonly',width=9)
        self.transport_box.pack(side='left')
        bar=ttk.Frame(keyboard,padding=(16,6));bar.grid(row=1,column=0,sticky='ew')
        self.controls=[]
        self.connect_btn=ttk.Button(bar,text='Connect',style='Accent.TButton',command=self.connect);self.connect_btn.pack(side='left',padx=(0,5))
        self.disconnect_btn=self.button(bar,'Disconnect',lambda:self.job('disconnect'),enabled_on_connect=True)
        ttk.Label(bar,text='Profile').pack(side='left',padx=(16,3));self.pbox=ttk.Combobox(bar,width=4,values=('1','2','3'),state='readonly',textvariable=self.pvar);self.pbox.pack(side='left')
        ttk.Label(bar,text='Layer (Auto for Fn)').pack(side='left',padx=(10,3));self.lbox=ttk.Combobox(bar,width=6,values=('0','1','2','Auto'),state='readonly',textvariable=self.lvar);self.lbox.pack(side='left')
        self.apply_btn=self.button(bar,'Apply / Read',self.apply)
        self.button(bar,'Read active map',lambda:self.job('refresh'))
        self.button(bar,'Read all 9',lambda:self.job('read_all'))
        ttk.Label(bar,textvariable=self.live,foreground='#91e6cd').pack(side='right')
        self.pbox.bind('<<ComboboxSelected>>',lambda e:self.apply());self.lbox.bind('<<ComboboxSelected>>',lambda e:self.apply())
        info=ttk.Frame(keyboard,padding=(16,5));info.grid(row=2,column=0,sticky='ew');ttk.Label(info,textvariable=self.map_status,font=('Segoe UI',12,'bold')).pack(side='left');ttk.Label(info,textvariable=self.test,foreground='#8cdbc4').pack(side='right');self.mode_btn=ttk.Button(info,text='Mode: TEST',command=self.toggle_mode);self.mode_btn.pack(side='right',padx=12)
        self.canvas=tk.Canvas(keyboard,bg=self.BG,highlightthickness=0,height=465);self.canvas.grid(row=3,column=0,sticky='nsew',padx=16,pady=3);self.canvas.bind('<Configure>',self.request_redraw)
        row=ttk.Frame(keyboard,padding=(16,2));row.grid(row=4,column=0,sticky='ew');ttk.Label(row,text='GREEN  pressed    •    DOT  tested    •    AMBER  staged    •    BLUE  selected',foreground=self.SUB).pack(side='left');ttk.Label(row,textvariable=self.counts_text,foreground=self.SUB).pack(side='right')
        controls=ttk.Frame(keyboard,padding=(16,8));controls.grid(row=5,column=0,sticky='ew')
        self.button(controls,'Clear Test',self.clear_test,False); self.button(controls,'Storage Status',lambda:self.job('storage'))
        self.factory_btn=self.button(controls,'Factory Reset',self.factory);self.write_btn=self.button(controls,'Write all remaps',self.write,style='Accent.TButton')
        self.button(controls,'Discard drafts',self.discard,False)
        self.nkro_btn=self.button(controls,'NKRO: --',self.toggle_nkro,False)
        ttk.Label(controls,textvariable=self.storage,foreground='#a7d8bd').pack(side='right')
        # All advanced key behaviors share this lower left-to-right feature row.
        self.feature_row=ttk.Frame(keyboard,padding=(16,0,16,5));self.feature_row.grid(row=6,column=0,sticky='ew')
        self.socd_btn=self.button(self.feature_row,'SOCD Settings',self.open_socd)
        self.macro_btn=self.button(self.feature_row,'Macro Settings',self.open_macro)
        self.mt_btn=self.button(self.feature_row,'Mod Tap',self.open_modtap)
        self.tg_btn=self.button(self.feature_row,'Toggle Key A',self.open_toggle)
        self.rgb_btn=self.button(self.feature_row,'RGB Lighting',self.open_rgb)
        edit=ttk.Frame(keyboard,padding=(16,5));edit.grid(row=7,column=0,sticky='ew')
        ttk.Label(edit,textvariable=self.sel_text,font=('Segoe UI',10,'bold'),width=39).pack(side='left')
        self.actbox=ttk.Combobox(edit,textvariable=self.actionvar,state='readonly',width=31);self.actbox.pack(side='left',padx=5);self.actbox.bind('<<ComboboxSelected>>',self.action_chosen)
        ttk.Label(edit,text='Hex').pack(side='left',padx=(8,4));self.hexentry=ttk.Entry(edit,textvariable=self.hexvar,width=8);self.hexentry.pack(side='left')
        self.stage_btn=ttk.Button(edit,text='Stage remap',command=self.stage);self.stage_btn.pack(side='left',padx=6)
        self.undo_btn=ttk.Button(edit,text='Undo key',command=self.undo);self.undo_btn.pack(side='left',padx=2)
        # Two explicit rows: a wrapping message, then the progress bar and
        # its read/write count. Do not let the expanding canvas clip either.
        self.footer=ttk.Frame(keyboard,padding=(16,4,16,10))
        self.footer.grid(row=8,column=0,sticky='ew')
        self.footer.columnconfigure(0,weight=1)
        self.status_label=ttk.Label(self.footer,textvariable=self.status,
                                    wraplength=900,foreground=self.SUB,justify='left',anchor='w')
        self.status_label.grid(row=0,column=0,columnspan=2,sticky='ew',pady=(0,4))
        self.pb=ttk.Progressbar(self.footer,maximum=100)
        self.pb.grid(row=1,column=0,sticky='ew',padx=(0,12))
        self.progress_label=ttk.Label(self.footer,textvariable=self.progress_text,
                                       anchor='e',foreground=self.SUB)
        self.progress_label.grid(row=1,column=1,sticky='e')
        self.footer.bind('<Configure>',self.resize_footer)
        self.install_key_guard(keyboard);root.bind_class('TestInputGuard','<KeyPress>',self.guard_key);root.bind_class('TestInputGuard','<KeyRelease>',self.guard_key)
        self.update_controls();self.refresh_text();root.protocol('WM_DELETE_WINDOW',self.close);root.after(25,self.drain)
        if demo:root.after(150,self.connect)
    def resize_footer(self,event):
        # Wrap at the available client width, including when Windows DPI or
        # maximization changes geometry. A longer message gets another line;
        # grid takes the needed space from the keyboard canvas, not the footer.
        width=max(100,event.width-36)
        if int(self.status_label.cget('wraplength'))!=width:
            self.status_label.configure(wraplength=width)
    def install_key_guard(self,w):
        tags=w.bindtags()
        if 'TestInputGuard' not in tags:w.bindtags(('TestInputGuard',)+tags)
        for child in w.winfo_children():self.install_key_guard(child)
    def guard_key(self,event):
        # Only suppress Tk control input, not global Windows shortcuts.
        if self.test_mode:return 'break'
    def toggle_mode(self):
        if self.busy:return
        self.test_mode=not self.test_mode
        self.mode_btn.configure(text='Mode: TEST' if self.test_mode else 'Mode: REMAP')
        self.canvas.focus_set()
        self.update_controls()
        self.status.set('Test mode: select Layer Auto and Apply / Read to test physical Fn / Fn_1. Windows shortcuts still work.' if self.test_mode else 'Remap mode: Profile / Fn controls and multimedia are at the top. Stage, then Write all remaps.')
    def button(self,parent,label,fn,enabled_on_connect=True,style=None):
        b=ttk.Button(parent,text=label,command=fn,style=style or 'TButton');b.pack(side='left',padx=3)
        if enabled_on_connect:self.controls.append(b)
        return b
    def init_bt_hosts(self,parent):
        self.bt_host_supported=False;self.bt_host_rows={}
        self.bt_host_status=tk.StringVar(value='Connect a JP_WIRELESS keyboard with FW v0.3.0.45 or newer.')
        self.bt_host_name=tk.StringVar()
        panel=ttk.Frame(parent,padding=20);panel.pack(fill='both',expand=True)
        ttk.Label(panel,text='BLUETOOTH PAIRED HOSTS',font=('Segoe UI',20,'bold')).pack(anchor='w')
        ttk.Label(panel,text='BLE identity address is the stored peer address, not the keyboard address. Names are App-supplied or manual aliases.',wraplength=950).pack(anchor='w',pady=8)
        cols=('slot','name','address','type','state','source')
        self.bt_host_table=ttk.Treeview(panel,columns=cols,show='headings',height=4,selectmode='browse')
        for c,title,width in zip(cols,('Slot','Host name / alias','Host identity address','Address type','Status','Name source'),(65,230,200,120,130,120)):
            self.bt_host_table.heading(c,text=title);self.bt_host_table.column(c,width=width,anchor='w',stretch=True)
        self.bt_host_table.pack(fill='x',pady=10)
        self.bt_host_table.bind('<<TreeviewSelect>>',self.bt_host_pick)
        bar=ttk.Frame(panel);bar.pack(fill='x',pady=8)
        self.bt_host_refresh=ttk.Button(bar,text='Refresh',command=lambda:self.job('bt_hosts'));self.bt_host_refresh.pack(side='left',padx=4)
        ttk.Label(bar,text='Selected slot alias:').pack(side='left',padx=8)
        self.bt_host_entry=ttk.Entry(bar,textvariable=self.bt_host_name,width=22);self.bt_host_entry.pack(side='left')
        self.bt_host_save=ttk.Button(bar,text='Save alias',command=lambda:self.bt_host_edit(1));self.bt_host_save.pack(side='left',padx=4)
        self.bt_host_clear=ttk.Button(bar,text='Clear alias',command=lambda:self.bt_host_edit(2));self.bt_host_clear.pack(side='left',padx=4)
        ttk.Label(panel,textvariable=self.bt_host_status,wraplength=950).pack(anchor='w',pady=10)
        self.show_bt_hosts([])
    def show_bt_hosts(self,rows):
        self.bt_host_rows={d['slot']:d for d in rows}
        self.bt_host_name.set('')
        for i in self.bt_host_table.get_children():self.bt_host_table.delete(i)
        for slot in range(1,5):
            d=self.bt_host_rows.get(slot)
            if d is None:values=(f'BT{slot}','--','--','--','Not read','--')
            elif not d['paired']:values=(f'BT{slot}','--','--','--','Not paired','--')
            else:values=(f'BT{slot}',d['name'] or '(unknown)',d['address'],{0:'Public',1:'Random',2:'Public ID',3:'Random ID'}.get(d['addr_type'],str(d['addr_type'])),
                         'Connected' if d['connected'] else 'Paired','Manual' if d['manual'] else 'Host App' if d['name'] else '--')
            self.bt_host_table.insert('','end',iid=str(slot),values=values)
        if rows:self.bt_host_status.set('Read from keyboard. Select a paired slot to edit its alias (maximum 18 UTF-8 bytes).')
    def bt_host_pick(self,event=None):
        sel=self.bt_host_table.selection()
        self.bt_host_name.set(self.bt_host_rows.get(int(sel[0]),{}).get('name','') if sel else '')
    def bt_host_edit(self,mode):
        sel=self.bt_host_table.selection()
        d=self.bt_host_rows.get(int(sel[0])) if sel else None
        if not d or not d['paired']:
            self.bt_host_status.set('Select a paired slot first.');return
        name=self.bt_host_name.get()
        if mode==1:
            try:bt_name_bytes(name)
            except ProtocolError as e:self.bt_host_status.set(str(e));return
        self.job('bt_host_set',d['slot'],mode,name,(d['addr_type'],d['addr']))
    def dfu_locked(self):
        d=self.dfu_state
        return bool(d and not (d['rc']==-95 and not d['capacity']) and (not d['confirmed'] or d['state']!=0 or d['reboot']))
    @staticmethod
    def page_alive(page):
        if page is None:return False
        try:return bool(page.win.winfo_exists())
        except tk.TclError:return False
    def retire_page(self,attr,page,watch=None,args=()):
        # Identity check prevents stale callbacks from removing a replacement.
        if getattr(self,attr,None) is not page:return
        setattr(self,attr,None)
        if watch:self.worker.jobs.put((watch,args))
        if self.page_alive(page):page.win.destroy()
    def prune_closed_pages(self):
        for attr,_,watch,args in self.SETTINGS_PAGES:
            page=getattr(self,attr,None)
            if page is not None and not self.page_alive(page):self.retire_page(attr,page,watch,args)
        page=self.dfu_page
        if page is not None and not self.page_alive(page):
            # Do not implicitly resume or abort a possibly active update.
            # Reopening the updater re-reads its actual device status.
            self.retire_page('dfu_page',page)
    def update_controls(self):
        self.prune_closed_pages()
        self.connect_btn.configure(state='disabled' if self.busy or self.connected or self.rf_owned() else 'normal')
        self.target_box.configure(state='disabled' if self.busy or self.connected else 'readonly')
        if hasattr(self,'transport_box'):self.transport_box.configure(state='disabled' if self.busy or self.connected else 'readonly')
        for b in self.controls:b.configure(state='normal' if self.connected and not self.busy and (not self.diagnostic or b is self.disconnect_btn) else 'disabled')
        self.mode_btn.configure(state='disabled' if self.diagnostic else 'normal')
        for box in (self.pbox,self.lbox):box.configure(state='readonly' if self.connected and not self.busy and not self.diagnostic else 'disabled')
        self.socd_btn.configure(state='normal' if self.connected and not self.busy and self.caps.get('socd') else 'disabled')
        if self.socd_page:self.socd_page.sync()
        self.macro_btn.configure(state='normal' if self.connected and not self.busy and self.caps.get('macro') else 'disabled')
        if self.macro_page:self.macro_page.sync()
        locked=self.dfu_locked()
        self.sync_nkro()
        if locked:
            for b in (self.apply_btn,self.factory_btn,self.write_btn,self.socd_btn,self.macro_btn,self.pbox,self.lbox):b.configure(state='disabled')
        self.dfu_btn.configure(state='normal' if self.connected and not self.busy and self.dfu_version_ok else 'disabled')
        if self.dfu_page:self.dfu_page.sync()
        self.mt_btn.configure(state='normal' if self.connected and not self.busy and self.mt_supported and not locked else 'disabled')
        if self.mt_page:self.mt_page.sync()
        self.tg_btn.configure(state='normal' if self.connected and not self.busy and self.tg_supported and not locked else 'disabled')
        if self.tg_page:self.tg_page.sync()
        self.rgb_btn.configure(state='normal' if self.connected and not self.busy and self.rgb_supported and not locked else 'disabled')
        if self.rgb_page:self.rgb_page.sync()
        if self.dfu_page:
            for b in (self.apply_btn,self.factory_btn,self.write_btn,self.socd_btn,self.macro_btn,self.mt_btn,self.tg_btn,self.rgb_btn,self.pbox,self.lbox):b.configure(state='disabled')
        self.update_editor_state()
        host_ready=self.connected and self.bt_host_supported and not self.busy and not locked and not self.dfu_page
        for b in (self.bt_host_refresh,self.bt_host_save,self.bt_host_clear,self.bt_host_entry):b.configure(state='normal' if host_ready else 'disabled')
    def sync_nkro(self):
        d=self.nkro_state
        if not self.connected or not self.caps.get('nkro') or not d:
            self.nkro_btn.configure(text='NKRO: --',state='disabled',style='TButton');return
        text='NKRO: '+('Enable' if d['enabled'] else 'Disable')
        if d['pending']:text='NKRO: Pending'
        elif d['rc']:text+=' !'
        if not d['report']:text+=' (Boot)'
        self.nkro_btn.configure(text=text,style='Accent.TButton' if d['enabled'] and not d['pending'] else 'TButton',state='normal' if not self.busy and not d['pending'] and not self.dfu_page and not self.dfu_locked() else 'disabled')
    def toggle_nkro(self):
        if self.connected and not self.busy and self.nkro_state and not self.nkro_state['pending'] and self.caps.get('nkro') and not self.dfu_page and not self.dfu_locked():
            self.job('nkro_set',not self.nkro_state['enabled'])
    def update_editor_state(self):
        k=self.selected; editable=not self.diagnostic and self.connected and not self.busy and not self.dfu_page and not self.dfu_locked() and not self.test_mode and k is not None and (*self.view,*k) in self.cache and (k not in ROTARY or self.caps.get('rotary'))
        self.actbox.configure(state='readonly' if editable else 'disabled');self.hexentry.configure(state='normal' if editable else 'disabled');self.stage_btn.configure(state='normal' if editable else 'disabled');self.undo_btn.configure(state='normal' if editable else 'disabled')
    def open_rgb(self):
        self.prune_closed_pages()
        if self.dfu_opening:return
        if not self.connected or self.busy or not self.rgb_supported or self.dfu_locked():return
        if self.rgb_page:self.rgb_page.win.lift();return
        if self.dfu_page or self.macro_page or self.socd_page or self.mt_page or self.tg_page:
            messagebox.showinfo('RGB Lighting','Close other settings windows before opening RGB diagnostics.');return
        self.rgb_page=RGBPage(self);self.worker.jobs.put(('rgb_watch',(True,)));self.job('rgb_info')
    def open_modtap(self):
        self.prune_closed_pages()
        if self.dfu_opening:return
        if not self.connected or self.busy or not self.mt_supported or self.dfu_locked():return
        if self.mt_page:self.mt_page.win.lift();self.mt_page.use_main();return
        if self.dfu_page or self.macro_page or self.socd_page or self.tg_page or self.rgb_page:
            messagebox.showinfo('Mod Tap','Close other settings windows before editing Mod Tap.');return
        self.mt_page=ModTapPage(self);self.job('mt_all')
    def open_toggle(self):
        self.prune_closed_pages()
        if self.dfu_opening:return
        if not self.connected or self.busy or not self.tg_supported or self.dfu_locked():return
        if self.tg_page:self.tg_page.win.lift();self.tg_page.use_main();return
        if self.dfu_page or self.macro_page or self.socd_page or self.mt_page or self.rgb_page:
            messagebox.showinfo('Toggle Key A','Close other settings windows before editing Toggle Key.');return
        self.tg_page=TogglePage(self);self.job('tg_all',int(self.tg_page.slot.get()))
    def open_dfu(self):
        self.prune_closed_pages()
        if self.dfu_opening or not self.connected or self.busy or not self.dfu_version_ok:return
        if self.dfu_page:self.dfu_page.win.deiconify();self.dfu_page.win.lift();return
        self.dfu_opening=True
        try:
            pages=[(attr,title,watch,args,getattr(self,attr)) for attr,title,watch,args in self.SETTINGS_PAGES if getattr(self,attr) is not None]
            if pages:
                names=', '.join(title for _,title,_,_,_ in pages)
                text=(f'Close {names} and open Firmware Update (USB / BLE)?\n\n'
                      'Unapplied editor changes will be discarded. Applied device settings are not changed or saved by closing the editors. '
                      'If you need to preserve unsaved settings after reboot, choose No and save them first. '
                      'The updater will stop RGB temporarily and check keyboard/storage idle. Release all held keys and Toggle latches.')
                if self.macro_page is not None and self.macro_page.dirty:
                    text+='\n\nWARNING: unsaved Macro steps will be discarded.'
                if not messagebox.askyesno('DFU - close settings',text,parent=self.root):return
                # Tk modal dialogs can process queued connection/status events.
                # Revalidate before closing anything, and avoid closing a new
                # page that was not included in the user's confirmation.
                self.prune_closed_pages()
                if not self.connected or self.busy or not self.dfu_version_ok or self.dfu_page:return
                if any(getattr(self,attr) is not None and getattr(self,attr) is not page for attr,_,_,_,page in pages):return
                for attr,_,watch,args,page in pages:self.retire_page(attr,page,watch,args)
            self.dfu_page=DFUPage(self)
            self.job('dfu_info')
        finally:
            self.dfu_opening=False
    def open_macro(self):
        self.prune_closed_pages()
        if self.dfu_opening:return
        if not self.connected or self.busy or not self.caps.get('macro'):return
        if self.macro_page:self.macro_page.win.lift();return
        if self.tg_page or self.mt_page or self.socd_page or self.dfu_page or self.rgb_page:messagebox.showinfo('Macro Settings','Close other settings windows first.');return
        self.macro_page=MacroPage(self);self.macro_page.submit('macro_read',0)
    def open_socd(self):
        self.prune_closed_pages()
        if self.dfu_opening:return
        if not self.connected or self.busy or not self.caps.get('socd'):return
        if self.socd_page:self.socd_page.win.lift();return
        if self.tg_page or self.mt_page or self.macro_page or self.dfu_page or self.rgb_page:messagebox.showinfo('SOCD Settings','Close other settings windows first.');return
        self.socd_page=SOCDPage(self);self.job('socd_all',0)
    def connect(self):
        if self.drafts and not messagebox.askyesno('Reconnect','Local drafts are retained from the previous connection. Confirm you are using the same keyboard. Continue?'):return
        self.job('connect',self.target_choice.get(),self.transport_choice.get())
    def rf_owned(self):
        return bool(getattr(getattr(self,'rf_dongle_page',None),'running',False))
    def rf_handoff(self):
        self.prune_closed_pages()
        if self.busy or self.dfu_page or self.dfu_locked():
            raise RuntimeError('Finish keyboard/DFU operation before RF test')
        if any(getattr(self,attr,None) for attr,*_ in self.SETTINGS_PAGES):
            raise RuntimeError('Close keyboard settings windows before RF test')
        ready=threading.Event();errors=[];abandoned=threading.Event()
        self.worker.jobs.put(('rf_handoff',(ready,errors,abandoned)))
        self.update_controls()
        return ready,errors,abandoned
    def job(self,kind,*args):
        if self.rf_owned():
            self.status.set('RF engineering session owns USB control. Stop it first.');return
        if self.busy:return
        if kind!='connect' and not self.connected:return
        if self.diagnostic and kind not in ('connect','disconnect') and not kind.startswith('dfu_'):
            self.status.set('Wireless diagnostic: only USB Debug and DFU are available.');return
        if self.dfu_page and not kind.startswith('dfu_') and kind not in ('connect','disconnect','refresh','read_all','storage'):
            self.status.set('Close Firmware Update before editing keyboard or RGB settings.');return
        if self.dfu_locked() and not kind.startswith('dfu_') and kind not in ('disconnect','refresh','read_all','storage','connect'):
            self.status.set('Settings are read-only during DFU transfer or unconfirmed trial.');return
        target=None
        if self.profile_supported and self.rgb_page and kind in PROFILE_RGB_JOBS:
            # Bind edits to the profile the user actually sees, not a newer poll.
            mutation=kind not in ('fx_power','fx_keypress','fx_lighting') or (args and (kind!='fx_lighting' or args[0]))
            if mutation:
                d=self.rgb_page.lighting_last
                if not d or not d['profile']:self.status.set('Read active RGB Profile first.');return
                target=d['profile']
        self.busy=True;self.status.set(kind.replace('_',' ').title()+' ...');self.progress_text.set('');self.pb['value']=0;self.update_controls();self.worker.jobs.put(('profile_rgb:'+kind,(target,*args)) if target else (kind,args))
    def apply(self):
        if not self.connected or self.busy:return
        self.job('switch',int(self.pvar.get()),AUTO if self.lvar.get()=='Auto' else int(self.lvar.get()))
    def current(self,k):
        key=(*self.view,*k);return self.drafts[key][1] if key in self.drafts else self.cache.get(key)
    def refresh_text(self):
        if self.diagnostic:
            self.map_status.set('WIRELESS GPIO DIAGNOSTICS');self.test.set('Input-only firmware');self.counts_text.set('');self.request_redraw();return
        n=sum(k[:2]==self.view for k in self.cache);self.map_status.set(f'VIEW  P{self.view[0]} / L{self.view[1]}   |   {n} read   |   {len(self.drafts)} staged across 9 maps')
        self.test.set(f'{len(self.tested)} / 124 keys   |   {len(self.rot_tested)} / 4 rotary directions   |   {len(self.held)} held')
        if self.enc_counts:self.counts_text.set('  |  '.join(f'E{i} CW={max(0,a-self.enc_base.get(i,(a,b))[0])} CCW={max(0,b-self.enc_base.get(i,(a,b))[1])}' for i,(a,b) in sorted(self.enc_counts.items())))
        else:self.counts_text.set('Encoder counters --')
        self.request_redraw()
    def request_redraw(self,event=None):
        if self.redraw_job is None:self.redraw_job=self.root.after_idle(self.draw)
    def draw(self):
        self.redraw_job=None;c=self.canvas;c.delete('all');w=max(1,c.winfo_width());h=max(1,c.winfo_height())
        if self.diagnostic:
            c.create_text(12,12,anchor='nw',text='Live USB Debug | JP_WIRELESS',fill=self.GREEN,font=('Segoe UI',16,'bold'))
            c.create_text(12,50,anchor='nw',width=max(1,w-24),text='\n\n'.join(self.diagnostic_lines[-6:]) or 'Waiting for GPIO logs ...',fill=self.TEXT,font=('Consolas',11))
            return
        u=max(.1,min((w-10)/24.5,(h-10)/8.65));ox=(w-24.5*u)/2;oy=(h-8.65*u)/2
        mt_keys={tuple(e[:4]) for e in self.mt_cache.values() if e!=MT_EMPTY} if self.mt_supported else set()
        tg_keys={tuple(e[:4]):int.from_bytes(e[4:6],'big') for e,_ in self.tg_cache.values() if e!=TG_EMPTY} if self.tg_supported else {}
        for k in TILES:
            x=ox+k.x*u;y=oy+k.y*u;gap=max(2,u*.055);x2=x+k.w*u-gap;y2=y+k.h*u-gap
            active=k.pos in self.held or self.rot_flash.get(k.pos,0)>time.monotonic();draft=(*self.view,*k.pos) in self.drafts
            outline=self.AMBER if draft else self.BLUE if k.pos==self.selected else '#456075';fill=self.GREEN if active else self.IDLE
            if k.rotary and not self.caps.get('rotary'):fill=self.GREEN if active else '#334152'
            tag=f'k{k.r}_{k.s}'; c.create_rectangle(x,y,x2,y2,fill=fill,outline=outline,width=2 if draft or k.pos==self.selected else 1,tags=(tag,))
            fs=max(7,min(11,int(u*.20)));a=self.current(k.pos)
            label_item=c.create_text((x+x2)/2,y+(y2-y)*.34,text=k.label,fill=self.TEXT,font=('Segoe UI',fs,'bold'),tags=(tag,))
            if k.y==0:
                # The compact top row must keep even Play/Pause within its
                # own tile at the minimum window size or increased DPI.
                while fs>5:
                    bb=c.bbox(label_item)
                    if bb and bb[0]>=x+1 and bb[2]<=x2-1:break
                    fs-=1;c.itemconfigure(label_item,font=('Segoe UI',fs,'bold'))
            s='--' if a is None else f'{a:04X}'
            if (*self.view,*k.pos) in mt_keys:s='MT '+s
            elif (*self.view,*k.pos) in tg_keys:s=f'TG {tg_keys[(*self.view,*k.pos)]:04X}'
            if k.rotary and not self.caps.get('rotary'):s='TEST'
            c.create_text((x+x2)/2,y+(y2-y)*.75,text=s,fill='#e2fff1' if active else self.SUB,font=('Consolas',max(6,min(10,int(u*(.155 if s.startswith(('MT ','TG ')) else .19))))),tags=(tag,))
            if k.pos in self.tested or k.pos in self.rot_tested:
                d=max(2,u*.045);c.create_oval(x2-2*d-3,y+3,x2-3,y+2*d+3,fill='#9cb7c5',outline='',tags=(tag,))
            c.tag_bind(tag,'<Button-1>',lambda e,p=k.pos:self.select(p))
        # Use spare top row for mode note (does not overlap keys).
        c.create_text(ox+.15*u,oy+1.38*u,anchor='w',text='Physical scan 17 R × 8 S  /  124 switches + 4 rotation directions',fill=self.SUB,font=('Segoe UI',max(8,int(u*.20))))
        if self.warning:c.create_text(ox+.15*u,oy+1.78*u,anchor='w',text=self.warning[:100],fill=self.AMBER,font=('Segoe UI',max(8,int(u*.18))))
    def select(self,pos):
        self.selected=pos;k=BY_POS[pos];a=self.current(pos);key=(*self.view,*pos)
        self.sel_text.set(f'{k.label}  R{k.r} S{k.s}  •  P{self.view[0]} L{self.view[1]}')
        choices=action_choices(self.view[1],k.rotary,self.caps.get('brightness',False),self.caps.get('consumer_full',False),self.caps.get('profile_direct',False),self.caps.get('macro',False),self.caps.get('nkro',False),self.caps.get('wireless_channels',False))
        self.actbox.configure(values=choices);self.hexvar.set('' if a is None else f'{a:04X}');self.actionvar.set('' if a is None else f'{a:04X}  {action_name(a)}')
        if key in self.drafts:self.sel_text.set(f'{k.label}  R{k.r} S{k.s}  {self.drafts[key][0]:04X} → {a:04X}')
        if self.mt_supported:
            for e in self.mt_cache.values():
                if tuple(e[:4])==key:
                    self.sel_text.set(f'{k.label} MT click {int.from_bytes(e[6:8],"big"):04X} / hold {int.from_bytes(e[4:6],"big"):04X}');break
        if self.tg_supported:
            for e,_ in self.tg_cache.values():
                if tuple(e[:4])==key:
                    self.sel_text.set(f'{k.label} TG {int.from_bytes(e[4:6],"big"):04X} / underlying Remap');break
        self.update_editor_state();self.request_redraw()
    def action_chosen(self,event=None):self.hexvar.set(self.actionvar.get().split()[0])
    def stage(self):
        if self.selected is None:return
        k=(*self.view,*self.selected)
        if k not in self.cache or self.busy or self.dfu_page or not self.connected or self.test_mode:return
        try:
            v=int(self.hexvar.get().strip(),16)
            if v in DIRECT_PROFILES and not self.caps.get('profile_direct'):raise ValueError('Direct profile switching requires FW v0.2.5.11.4 / PC01.')
            if v in CONTROL_ORDER and self.selected in ROTARY:raise ValueError('Profile / Fn controls require a physical press key (including encoder push), not a rotation direction.')
            if v in EXTENDED_MEDIA and not self.caps.get('consumer_full'):raise ValueError('Extended multimedia requires FW v0.2.5.11.3 / CM01.')
            if v in BRIGHTNESS and not self.caps.get('brightness'):raise ValueError('Screen brightness requires FW v0.2.5.11.2 or a compatible CC01 firmware.')
            if not valid_action(v,k[1],self.selected in ROTARY,self.caps.get('brightness',False),self.caps.get('consumer_full',False),self.caps.get('profile_direct',False),self.caps.get('macro',False),self.caps.get('nkro',False),self.caps.get('wireless_channels',False)):raise ValueError('Unsupported native action. Use 10E9 / 10EA for volume, not raw usage 00E9 / 00EA.')
            if self.selected in ROTARY and not self.caps.get('rotary'):raise ValueError('Encoder rotation remap requires the EN01 firmware extension.')
            old=self.drafts.get(k,(self.cache[k],None))[0]
            if v==self.cache[k]:self.drafts.pop(k,None)
            else:self.drafts[k]=(old,v)
            self.select(self.selected);self.refresh_text();self.status.set('Remap staged locally. No device write until Write all remaps.')
        except ValueError as e:messagebox.showerror('Remap',str(e))
    def undo(self):
        if self.selected is not None and not self.busy:self.drafts.pop((*self.view,*self.selected),None);self.select(self.selected);self.refresh_text()
    def discard(self):
        if not self.busy and self.drafts and messagebox.askyesno('Discard drafts','Discard all local staged remaps? Device mappings are not changed.'):
            self.drafts.clear();self.refresh_text()
            if self.selected:self.select(self.selected)
            if self.dfu_page:self.dfu_page.sync()
    def write(self):
        if not self.drafts: self.status.set('No staged remaps. Click a key and Stage remap first.');return
        if messagebox.askyesno('Write remaps',f'Write {len(self.drafts)} staged remaps across {len({k[:2] for k in self.drafts})} map(s)?\nRelease all keys and keep USB connected until SAVED.\nWrites are verified individually; an interrupted batch may be partially applied.'):
            self.job('write',dict(self.drafts))
    def factory(self):
        if getattr(self,'transport_choice',None) and self.transport_choice.get()!='USB':
            if not messagebox.askyesno('Bluetooth Factory Reset','Reset settings and delete BT1~BT4 bonds? Bluetooth will disconnect. Switch to USB to verify actual reset outcome before pairing again. Do not retry blindly.'):return
            self.job('reset');return
        if messagebox.askyesno('Keymap Factory Reset','Restore all 9 keymaps and rotary defaults, reset NKRO to Enable, and clear all SOCD groups, Macro slots, Mod Tap and Toggle Key bindings (if supported)?\nThis replaces saved user settings, clears BT1~BT4 pairing records on FW v0.3.0.36 JP_WIRELESS, resets Active Profile to 1 and Auto layer.\nRelease all keys. Do not unplug. Reset may take up to 30 seconds for a reply; the app then reads all 9 maps and supported SOCD groups.\nLocal staged changes will be discarded after verified reset.'):
            self.job('reset')
    def clear_test(self):
        self.held.clear();self.press_seen.clear();self.tested.clear();self.rot_tested.clear();self.rot_flash.clear();self.enc_base=dict(self.enc_counts);self.warning='';self.snapshot_valid=False;self.refresh_text();self.status.set('Test indicators cleared. Device keymaps unchanged. Held keys may light again when sampled.')
    def edge(self,pos,down):
        if pos not in BY_POS or pos in ROTARY:
            self.warning=f'Unexpected physical coordinate R{pos[0]} S{pos[1]}';self.request_redraw();return
        if down:self.held.add(pos);self.press_seen.add(pos)
        else:
            self.held.discard(pos)
            if pos in self.press_seen:self.tested.add(pos);self.press_seen.discard(pos)
        self.refresh_text()
    def pulse(self,pos):
        self.rot_tested.add(pos);self.rot_flash[pos]=time.monotonic()+.18;self.refresh_text();self.root.after(200,self.request_redraw)
    def debug(self,line):
        if getattr(self,"battery_recorder",None):self.battery_recorder.feed(line)
        if self.diagnostic:
            if line.startswith(('[WIRELESS_GPIO]','[WIRELESS_POWER]','[HOST] WARN')):
                self.diagnostic_lines=(self.diagnostic_lines+[line])[-12:];self.request_redraw()
            return
        m=re.search(r'\[MATRIX_RAW\] (PRESS|RELEASE) R(\d+) S(\d+)',line)
        if m:self.edge((int(m[2]),int(m[3])),m[1]=='PRESS');return
        m=re.search(r'\[ENCODER\] ENC([12]) DIR=(CW|CCW) STEP=',line)
        if m:self.pulse((16,2*(int(m[1])-1)+(m[2]=='CCW')));return
        m=re.search(r'\[ENCODER_STATUS\] ENC([12]) AB=\d+ CW=(\d+) CCW=(\d+)',line)
        if m:
            i=int(m[1]);n=(int(m[2]),int(m[3]));old=self.enc_counts.get(i);self.enc_counts[i]=n
            if i not in self.enc_base or (old is not None and any(n[j]<old[j] for j in range(2))):self.enc_base[i]=n
            if old is not None:
                for j in range(2):
                    if n[j]>old[j]:self.pulse((16,2*(i-1)+j))
            self.refresh_text();return
        m=re.search(r'\[DEBUG\].*\bdrop=(\d+)',line)
        if m:
            n=int(m[1]);old=self.debug_drop;self.debug_drop=n
            if old is not None and n>old:self.log_loss(f'Debug drops +{n-old}; repeat affected keys')
        if '[HOST] WARN' in line:self.log_loss('Debug packet loss; repeat affected tests')
        if '[MATRIX]' in line and 'FAULT' in line:self.log_loss('Matrix fault; reconnect before test')
    def log_loss(self,text):
        self.loss+=1;self.warning=text;self.held.clear();self.press_seen.clear();self.snapshot_valid=False;self.refresh_text()
    def snapshot(self,positions):
        if positions is None:
            self.held.clear();self.press_seen.clear();self.snapshot_valid=False;self.warning='Matrix snapshot not ready';self.refresh_text();return
        actual=positions.intersection(PHYSICAL)
        if positions-actual:self.warning='Unexpected physical matrix coordinate detected'
        if self.snapshot_valid:
            for p in actual-self.held:self.press_seen.add(p)
            for p in self.held-actual:
                if p in self.press_seen:self.tested.add(p);self.press_seen.discard(p)
        changed=actual!=self.held or not self.snapshot_valid
        self.held=actual;self.snapshot_valid=True
        if changed:self.refresh_text()
    def active(self,p):
        self.caps=p;self.last_active=p;forced=p['forced'];self.live.set(f'ACTIVE  P{p["profile"]} / L{p["layer"]}  ({"Auto" if forced==AUTO else "Forced"})')
        if not self.busy:
            self.pvar.set(str(p['profile']));self.lvar.set('Auto' if forced==AUTO else str(forced))
    def nv(self,n):
        self.mt_supported=n.get('modtap',False)
        if not self.mt_supported:self.mt_cache.clear()
        self.tg_supported=n.get('toggle',False)
        self.rgb_supported=n.get('rgb',False)
        self.rgb_static_supported=n.get('rgb_static',False)
        if not self.tg_supported:self.tg_cache.clear()
        s='BLOCKED' if not n['ready'] or n['blocked'] else 'PENDING RAM' if n['dirty'] else 'ERROR' if n['error'] else 'SAVED' if n['saved'] else 'DEFAULTS'
        self.storage.set(f'Device: {s}  |  Saved P{n["saved"] or "--"}  |  Writes {n["writes"]}  |  rc {n["error"]}')
    def drain(self):
        self.prune_closed_pages()
        try:
            for _ in range(400):
                kind,val=self.events.get_nowait()
                if kind=='resolved_target':
                    self.target_choice.set(val)
                elif kind=='diagnostic_connected':
                    self.target_choice.set('JP_WIRELESS')
                    self.connected=True;self.diagnostic=True;self.dfu_version_ok=True;self.caps={};self.last_active={};self.nkro_state=None;self.profile_supported=False;self.independent_supported=False;self.fx_supported=False;self.mt_supported=False;self.tg_supported=False;self.rgb_supported=False;self.rgb_static_supported=False
                    self.cache.clear();self.mt_cache.clear();self.tg_cache.clear();self.selected=None;self.diagnostic_lines=[];self.clear_test();self.fw.set('FW '+val);self.conn.set('USB 195D:9000 | Wireless Debug');self.live.set('Diagnostic only');self.storage.set('Keymap storage unavailable');self.sel_text.set('GPIO / power input monitoring');self.status.set('Connected: JP_WIRELESS diagnostic. USB Debug and USB DFU only.');self.update_controls()
                elif kind=='connected':
                    self.diagnostic=False
                    version,p=val;self.profile_supported=tuple(map(int,version.split('.')))>=(0,2,5,29);self.independent_supported=tuple(map(int,version.split('.')))>=(0,2,5,28);self.fx_supported=tuple(map(int,version.split('.')))>=(0,2,5,22);self.dfu_state=None;self.dfu_version_ok=tuple(map(int,version.split('.')))>=( (0,3,0,39) if hasattr(self,'transport_choice') and self.transport_choice.get()!='USB' else (0,2,5,14));self.connected=True;self.mt_supported=False;self.mt_cache.clear();self.tg_supported=False;self.rgb_supported=False;self.rgb_static_supported=False;self.tg_cache.clear();self.cache.clear();self.enc_counts.clear();self.clear_test();self.debug_drop=None;self.fw.set('FW '+('0.2.5.20.1' if version=='0.2.5.21' else version));self.conn.set('DEMO' if self.demo else (self.transport_choice.get() if hasattr(self,'transport_choice') and self.transport_choice.get()!='USB' else 'USB 195D:9000'));self.active(p)
                    if not p['rotary']:self.warning='Rotation test only; update firmware for CW/CCW remap.'
                    self.status.set('Connected. Direct Profile 1/2/3, cycle, Fn / Fn_1 and all 28 Consumer actions enabled.' if p.get('profile_direct') and p.get('consumer_full') else 'Connected. All 28 Consumer actions enabled.' if p.get('consumer_full') else 'Connected. 8 media / brightness actions available; update FW for extended multimedia.' if p.get('brightness') else 'Connected. 6 basic media actions available; update FW for expanded controls.')
                elif kind=='bt_host_supported':
                    self.bt_host_supported=val;self.show_bt_hosts([]);self.bt_host_status.set('Refresh to read paired hosts.' if val else 'Host Information requires FW v0.3.0.45 or newer.');self.update_controls()
                elif kind=='bt_hosts':self.show_bt_hosts(val)
                elif kind=='bt_host_error':self.show_bt_hosts([]);self.bt_host_status.set(val)
                elif kind=='disconnected':
                    self.bt_host_supported=False;self.show_bt_hosts([]);self.bt_host_status.set('Disconnected. Connect keyboard to read host information.')
                    self.battery_recorder.usb_disconnected()
                    self.nkro_state=None
                    self.connected=False;self.diagnostic=False;self.diagnostic_lines=[];self.caps={};self.last_active={};self.independent_supported=False;self.profile_supported=False;self.fx_supported=False;self.dfu_state=None;self.mt_supported=False;self.mt_cache.clear();self.tg_supported=False;self.rgb_supported=False;self.rgb_static_supported=False;self.tg_cache.clear();self.cache.clear();self.clear_test();self.fw.set('FW --');self.conn.set('Disconnected');self.live.set('Active --');self.storage.set('Storage --');self.status.set(val+'; local drafts retained.');self.update_controls()
                    if self.socd_page:self.socd_page.live.set('Disconnected - no live data')
                    if self.macro_page:self.macro_page.disconnected()
                elif kind=='active':
                    self.active(val)
                    if self.connected and not self.busy and self.view!=(val['profile'],val['layer']):self.job('refresh')
                elif kind=='nv':self.nv(val)
                elif kind=='nkro_status':
                    previous=self.nkro_state;self.nkro_state=val;self.sync_nkro()
                    if val['rc'] and (not previous or previous['rc']!=val['rc']):self.status.set(f'NKRO save/operation rc={val["rc"]}; check storage and release all keys.')
                elif kind=='nkro_result':self.status.set(val)
                elif kind=='rgb_status':
                    if self.rgb_page:self.rgb_page.show(val)
                elif kind=='fx_status':
                    if self.rgb_page:self.rgb_page.show_fx(val)
                elif kind=='fx_power':
                    if self.rgb_page:self.rgb_page.show_power(val)
                elif kind=='fx_keypress':
                    if self.rgb_page:self.rgb_page.show_keypress(val)
                elif kind=='lock_colors':
                    if self.rgb_page:self.rgb_page.show_lock_colors(val)
                elif kind=='fx_lighting':
                    if self.rgb_page:self.rgb_page.show_lighting(val)
                elif kind=='rgb_apply_status':
                    self.status.set(val)
                    if self.rgb_page:self.rgb_page.status.set(val)
                elif kind=='fx_pixel_read':
                    if self.rgb_page:self.rgb_page.show_pixel(val)
                elif kind=='rgb_scan_progress':
                    if self.rgb_page:self.rgb_page.scan_progress(val)
                elif kind=='rgb_scan_result':
                    if self.rgb_page:self.rgb_page.scan_result(val)
                elif kind=='dfu_status':
                    self.dfu_state=val
                    if self.dfu_page:self.dfu_page.sync()
                    self.update_controls()
                elif kind=='dfu_progress':
                    i,n=val;self.pb['value']=i*100/max(n,1);self.progress_text.set(f'DFU {i:,}/{n:,}')
                    if self.dfu_page:self.dfu_page.pb['value']=i*100/max(n,1);self.dfu_page.progress.set(f'{i:,} / {n:,} bytes')
                elif kind=='dfu_message':
                    self.status.set(val)
                    if self.dfu_page:self.dfu_page.msg.set(val)
                elif kind=='mt_all':
                    self.mt_cache=dict(val);self.refresh_text()
                    if self.mt_page:self.mt_page.refresh();self.mt_page.load_slot(int(self.mt_page.slot.get()));self.mt_page.status.set('Device readback complete.')
                elif kind=='mt_slot':
                    i,e=val;self.mt_cache[i]=e;self.refresh_text()
                    if self.mt_page:self.mt_page.refresh();self.mt_page.load_slot(i)
                elif kind=='mt_info':
                    if self.mt_page:self.mt_page.info(val)
                elif kind=='mt_result':
                    self.status.set(val)
                    if self.mt_page:self.mt_page.status.set(val)
                elif kind=='tg_all':
                    self.tg_cache=dict(val);self.refresh_text()
                    if self.tg_page:self.tg_page.refresh();self.tg_page.load_slot(int(self.tg_page.slot.get()));self.tg_page.status.set('Device readback complete.')
                elif kind=='tg_slot':
                    i,e=val;self.tg_cache[i]=e;self.refresh_text()
                    if self.tg_page:self.tg_page.refresh_slot(i);self.tg_page.load_slot(i)
                elif kind=='tg_live_slot':
                    i,e=val
                    if self.tg_cache.get(i)!=e:
                        self.tg_cache[i]=e;self.refresh_text()
                        if self.tg_page:self.tg_page.refresh_slot(i)
                elif kind=='tg_info':
                    if self.tg_page:self.tg_page.info(val)
                elif kind=='tg_released':
                    self.tg_cache={i:(e,False) for i,(e,_) in self.tg_cache.items()}
                    if self.tg_page:self.tg_page.refresh()
                elif kind=='tg_result':
                    self.status.set(val)
                    if self.tg_page:self.tg_page.status.set(val)
                elif kind=='macro_data':
                    if self.macro_page:self.macro_page.load(*val)
                elif kind=='macro_count':
                    if self.macro_page:self.macro_page.show_count(*val)
                elif kind=='macro_step':
                    if self.macro_page:self.macro_page.show_step(*val)
                elif kind=='macro_live':
                    if self.macro_page:self.macro_page.show_live(val)
                elif kind=='macro_reset':
                    if self.macro_page:self.macro_page.load(0,[],True)
                elif kind=='socd_all':
                    if self.socd_page:self.socd_page.load_all(val)
                elif kind=='socd_group':
                    if self.socd_page:self.socd_page.load_group(*val)
                elif kind=='socd_live':
                    if self.socd_page:self.socd_page.live_group(*val)
                elif kind=='socd_result':
                    self.status.set(val)
                    if self.socd_page:self.socd_page.status.set(val)
                elif kind=='power_telemetry_capability':self.battery_recorder.set_api_available(*val)
                elif kind=='power_telemetry':self.battery_recorder.feed_api(val)
                elif kind=='debug':self.debug(val)
                elif kind=='snapshot':self.snapshot(val)
                elif kind=='map':
                    p,l,data=val;self.cache.update(data);self.refresh_text()
                elif kind=='view':
                    self.view=val;self.refresh_text()
                    if self.selected:self.select(self.selected)
                elif kind=='progress':
                    i,n,msg=val;self.pb['value']=i*100/max(n,1);self.progress_text.set(f'{msg}: {i}/{n}')
                    if self.macro_page and self.macro_page.pending_task=='macro_write':self.macro_page.status.set(f'{msg}: {i}/{n} steps. Verifying and saving to RRAM ...')
                elif kind=='committed':
                    for k in val:self.drafts.pop(k,None)
                    self.status.set(f'{len(val)} remaps verified and SAVED.');self.refresh_text()
                elif kind=='reset_verified':
                    self.drafts.clear();self.cache.clear();self.clear_test();self.active(val);self.view=(1,0);self.status.set('Factory reset saved; reading all 9 maps and supported SOCD groups ...')
                elif kind=='factory_done':self.status.set(f'Factory reset verified. {val} keymap entries read; '+('120 SOCD groups cleared. ' if self.caps.get('socd') else 'all maps refreshed. ')+('10 Macro slots cleared. ' if self.caps.get('macro') else '')+('128 Mod Tap slots cleared. ' if self.mt_supported else '')+('128 Toggle slots cleared.' if self.tg_supported else ''));self.refresh_text()
                elif kind=='error':
                    self.status.set('ERROR: '+val+' | Keep USB connected; refresh actual device values before retrying.')
                    if self.socd_page:self.socd_page.status.set('ERROR: '+val)
                    if self.macro_page:self.macro_page.operation_error(val)
                    if self.dfu_page:self.dfu_page.msg.set('ERROR: '+val)
                    if self.mt_page:self.mt_page.status.set('ERROR: '+val)
                    if self.tg_page:self.tg_page.status.set('ERROR: '+val)
                    if self.rgb_page:self.rgb_page.status.set('ERROR: '+val)
                    messagebox.showerror('Keyboard Test',val,parent=self.rgb_page.win if self.rgb_page else self.dfu_page.win if self.dfu_page else self.tg_page.win if self.tg_page else self.mt_page.win if self.mt_page else self.macro_page.win if self.macro_page else self.socd_page.win if self.socd_page else self.root)
                elif kind=='done':
                    self.busy=False;self.pb['value']=0;self.progress_text.set('')
                    if self.dfu_page and val.startswith('dfu_'):
                        self.dfu_page.uploading=False;self.dfu_page.finish_task(val)
                    self.update_controls()
                    if self.rgb_page:self.rgb_page.operation_done(val)
                    if self.macro_page and val.startswith('macro_'):self.macro_page.finish_task()
                    if self.last_active and self.connected:self.active(self.last_active)
                    if self.selected:self.select(self.selected)
                    if self.connected and not self.diagnostic and val in ('connect','switch','refresh','read_all') and not self.status.get().startswith('ERROR'):
                        self.status.set('Map readback complete. Layer Auto enables physical Fn / Fn_1; numbered Layers force the test Layer. Check Storage Status for saved settings.')
        except queue.Empty:pass
        self.root.after(25,self.drain)
    def close(self):
        self.prune_closed_pages()
        if self.busy:
            messagebox.showwarning('Busy','A device operation is running. Wait for its result before closing.');return
        if self.rgb_page:
            self.rgb_page.close();return
        if self.dfu_page:
            self.dfu_page.close();return
        if (self.drafts or (self.macro_page and self.macro_page.dirty)) and not messagebox.askyesno('Close','Discard local drafts and close? Already written device values are not undone.'):return
        if self.rf_dongle_page.running:
            self.rf_dongle_page.cancel()
            messagebox.showinfo('RF test','Wait for RF operation to finish before closing.');return
        self.battery_recorder.stop()
        self.worker.jobs.put(('quit',()));self.root.destroy()


def selftest():
    d=bytearray(b'BTH\x01'+bytes(28));d[4]=1;d[5]=15;d[6]=1;d[7]=3;d[8:14]=bytes(range(6));d[14:17]=b'PC1'
    h=decode_bt_host(d,1);assert h['manual'] and h['connected'] and h['address']=='05:04:03:02:01:00' and h['name']=='PC1'
    assert len(bt_name_bytes('測試鍵盤測試鍵盤',True))==18
    d[5]=128;d[8:12]=(-16).to_bytes(4,'little',signed=True)
    try:decode_bt_host(d,1)
    except ProtocolError:pass
    else:raise AssertionError('host errno not rejected')

    class ResetTimeoutTransport:
        def __init__(self):self.calls=[]
        def rpc(self,cmd,args=(),**kw):
            self.calls.append((cmd,args,kw.get('timeout')))
            raise TransportError('simulated timeout')
    timeout_transport=ResetTimeoutTransport()
    try:Client(timeout_transport).factory()
    except TransportError as e:assert 'outcome unknown' in str(e)
    else:raise AssertionError('Factory reset timeout was not reported')
    assert timeout_transport.calls==[(3,(78,86,1),30000)]
    class ResetBusyTransport:
        def __init__(self):self.calls=[]
        def debug_packets(self):return ()
        def rpc(self,cmd,args=(),**kw):
            self.calls.append(cmd)
            d=bytearray(32);d[:7]=b'NV\x01\x01\x01\x01\x01'
            struct.pack_into('<i',d,16,-16)
            return bytes(d)
    busy_transport=ResetBusyTransport()
    try:Client(busy_transport).factory()
    except ProtocolError as e:assert 'Factory reset busy' in str(e)
    else:raise AssertionError('Factory reset busy was not reported')
    assert busy_transport.calls==[3]
    class ProbeTransport:
        def __init__(self,mode):self.mode=mode;self.calls=[]
        def debug_packets(self):return ()
        def rpc(self,cmd,args=(),**kw):
            self.calls.append((cmd,args,kw.get('timeout')))
            if args==(78,86,0):
                if self.mode=='timeout':raise TransportError('probe timeout')
                d=bytearray(32);d[:7]=b'FP\x01\x01\x01\x01\x01'
                if self.mode in ('busy','ble_gate'):struct.pack_into('<i',d,16,-16)
                if self.mode=='ble_gate':
                    d[20:24]=b'FG\x01\x04';struct.pack_into('<i',d,24,-5)
                if self.mode=='stale':d[:2]=b'NV'
                return bytes(d)
            raise TransportError('reset timeout')
    for mode in ('timeout','busy','ble_gate','stale','ok'):
        t=ProbeTransport(mode);c=Client(t);c.factory_probe_supported=True
        try:c.factory()
        except (TransportError,ProtocolError) as e:
            assert ('outcome unknown' if mode=='ok' else 'NOT sent') in str(e)
            if mode=='ble_gate':assert 'BLE settings unavailable' in str(e) and 'BLE rc=-5' in str(e)
        else:raise AssertionError('Expected preflight/reset failure')
        assert t.calls==[(3,(78,86,0),5000)]+([(3,(78,86,1),30000)] if mode=='ok' else [])
    print('[FACTORY_RESET_APP_SELFTEST] PASS timeout, busy, distinct preflight, no reset on preflight failure, no automatic retry')
    class DiagnosticTransport:
        diagnostic=True
        def __init__(self):self.commands=[]
        def debug_packets(self):return ()
        def rpc(self,cmd,args=(),**kw):
            self.commands.append(cmd)
            if cmd==1:return b'FW 0.3.0.1'.ljust(32,b'\x00')
            if cmd==0xD0:return b'DF\x01\xd0'+struct.pack('<iBBBBIIIII',0,0,27,0,1,0,0,0x00030001,524288,DFU_TARGET)
            raise AssertionError(f'Unexpected diagnostic command {cmd:02X}')
    t=DiagnosticTransport();events=[];c=Client(t,lambda *a:events.append(a))
    assert c.connect() is None and t.commands==[1,0xD0] and ('diagnostic_connected','0.3.0.1') in events
    assert c.dfu_prepare()['capacity']==524288 and not c.caps and not c.rgb_supported
    try:c.profile()
    except ProtocolError:pass
    else:raise AssertionError('Unsupported diagnostic profile command accepted')
    assert t.commands==[1,0xD0,0xD0]
    t=DiagnosticTransport();t.diagnostic=False;t.product='nRF54LM20A USB Keymap Lab'
    c=Client(t,target='JP_WIRELESS');assert c.connect() is None and t.commands==[1,0xD0]
    t=DiagnosticTransport();t.diagnostic=False;t.product='nRF54LM20A USB Keymap Lab'
    t.debug_packets=lambda: [b'[WIRELESS_GPIO] SW_STATUS=H'.ljust(64,b'\x00')]
    c=Client(t);assert c.connect() is None and t.commands==[1,0xD0]
    t=DiagnosticTransport();t.diagnostic=False;t.product='nRF54LM20A USB Keymap Lab'
    c=Client(t)
    try:c.connect()
    except ProtocolError as e:assert 'Select JP_WIRE or JP_WIRELESS' in str(e)
    else:raise AssertionError('Ambiguous shared firmware identity accepted')
    assert t.commands==[1]
    for version,release in [('0.3.0.2',0x00030002),('0.3.0.3',0x00030003)]:
        t=DiagnosticTransport();t.diagnostic=False
        t.product='nRF54LM20A USB Keymap Lab'
        def version_rpc(cmd,args=(),**kw):
            t.commands.append(cmd)
            if cmd==1:return ('FW '+version).encode().ljust(32,b'\x00')
            if cmd==0xD0:return b'DF\x01\xd0'+struct.pack('<iBBBBIIIII',0,0,29,0,4,0,0,release,524288,DFU_TARGET)
            raise AssertionError(f'Unexpected diagnostic command {cmd:02X}')
        t.rpc=version_rpc;t.debug_packets=lambda:[b'[WIRELESS_GPIO] SW_STATUS=L'.ljust(64,b'\x00')]
        c=Client(t);assert c.connect() is None and t.commands==[1,0xD0]
        assert c.dfu['trial'] and not c.dfu['confirmed'] and c.dfu['swap']==4
    # New full/diagnostic capability response is authoritative even if Windows
    # retains the other SKU's product string.
    t=DiagnosticTransport();t.diagnostic=False
    def cap_rpc(cmd,args=(),**kw):
        t.commands.append(cmd)
        if cmd==1:return b'FW 0.3.0.4'.ljust(32,b'\x00')
        if cmd==2:return b'CAP\x01\x01\x00\x00'.ljust(32,b'\x00')
        if cmd==0xD0:return b'DF\x01\xd0'+struct.pack('<iBBBBIIIII',0,0,27,0,1,0,0,0x00030004,524288,DFU_TARGET)
        raise AssertionError(f'Unexpected diagnostic command {cmd:02X}')
    t.rpc=cap_rpc;c=Client(t);assert c.connect() is None and t.commands==[1,2,0xD0]
    # Full Wireless should call profile rather than being forced to diagnostic.
    t=DiagnosticTransport()
    def full_rpc(cmd,args=(),**kw):
        t.commands.append(cmd)
        if cmd==1:return b'FW 0.3.0.4'.ljust(32,b'\x00')
        if cmd==2:return b'CAP\x01\x01\x01\x00'.ljust(32,b'\x00')
        raise AssertionError(f'Unexpected command {cmd:02X}')
    t.rpc=full_rpc;c=Client(t,target='JP_WIRELESS')
    c.profile=lambda: dict(storage=True,forced=255);c.nv=lambda:{};c.dfu_info=lambda:{};c.nkro_status=lambda:{}
    assert c.connect()['storage'] and not c.diagnostic and c.wireless and t.commands==[1,2]
    assert not c.wireless_channels_supported
    # CAP byte 8 is an explicit opt-in, not inferred from version or USB name.
    for sku,full,feature,expected in ((1,1,1,True),(1,1,0,False),(0,1,1,False),(1,0,1,False)):
        t=DiagnosticTransport()
        t.diagnostic=False
        cap=(b'CAP\x01'+bytes((sku,full,0,0,feature))).ljust(32,b'\x00')
        def channels_rpc(cmd,args=(),**kw):
            if cmd==1:return b'FW 0.3.0.30'.ljust(32,b'\x00')
            if cmd==2:return cap
            raise AssertionError(f'Unexpected command {cmd:02X}')
        t.rpc=channels_rpc;c=Client(t)
        c.profile=lambda: dict(storage=True,forced=255);c.nv=lambda:{};c.dfu_info=lambda:{};c.nkro_status=lambda:{}
        c.connect()
        assert c.wireless_channels_supported==expected
    print('[WIRELESS_REMAP_APP_SELFTEST] PASS explicit full-wireless capability; legacy, wired, diagnostic disabled')
    print('[WIRELESS_DIAGNOSTIC_SELFTEST] PASS cached product, explicit target, v0.3.0.1-3 trial recognition, ambiguous ID and no Profile GET')
    assert len(PHYSICAL)==124 and len(ROT_POS)==4
    # AI-PM is immediately right of Quick 2 in the same row, with no
    # overlap with the right encoder group or clipping at the canvas edge.
    quick,ai,enc=BY_POS[(16,7)],BY_POS[(16,6)],BY_POS[(16,3)]
    assert quick.label=='Quick 2' and ai.label=='AI-PM' and ai.default==0x4010 and not ai.rotary
    assert quick.y==ai.y==enc.y==0 and abs(quick.x+quick.w-ai.x)<1e-9
    top=sorted((k for k in TILES if k.y==0),key=lambda k:k.x)
    assert len(top)==17 and all(a.x+a.w<=b.x+1e-9 for a,b in zip(top,top[1:]))
    assert abs(top[-1].x+top[-1].w-24.5)<1e-9
    assert (BY_POS[(16,5)].x,BY_POS[(16,5)].y,BY_POS[(16,5)].w)==(21.3,1.05,3.2)
    print('[LAYOUT_SELFTEST] PASS: AI-PM beside Quick 2, 17 top controls, no overlap, Access menu unchanged')
    assert valid_action(0xFFFF,1) and not valid_action(0xFFFF,0) and not valid_action(0x2001,1,True)
    assert valid_action(0x10E9,0,True)
    assert not valid_action(0x106F,0,True) and valid_action(0x106F,0,True,True)
    assert not valid_action(0x00E9,0) and not valid_action(0x00EA,0)
    assert len(MEDIA_ORDER)==28 and len(MEDIA)==28
    assert action_choices(0,False,True,True,True)[:6] == [f'{v:04X}  {ACTIONS[v]}' for v in CONTROL_ORDER]
    assert action_choices(0,False,True,True)[:3] == [f'{v:04X}  {ACTIONS[v]}' for v in CONTROL_ORDER[3:]]
    assert all(not valid_action(v,0,True,True,True,True) for v in CONTROL_ORDER)
    assert all(valid_action(v,0,False,True,True,True) for v in CONTROL_ORDER)
    assert all(not valid_action(v,0,False,True,True) for v in DIRECT_PROFILES)
    assert action_choices(0,True,True,True)[:28] == [f'{v:04X}  {ACTIONS[v]}' for v in MEDIA_ORDER]
    assert action_choices(0,True,True)[:8] == [f'{v:04X}  {ACTIONS[v]}' for v in BASE_MEDIA_ORDER]
    assert not any(valid_action(v,0,True,True) for v in EXTENDED_MEDIA)
    assert not any('Brightness' in x for x in action_choices(0,True,False))
    t=DemoTransport();events=[];c=Client(t,lambda *a:events.append(a));p=c.connect();assert p['rotary'] and p['snapshot'] and p['brightness'] and p['consumer_full'] and p['profile_direct']
    a=c.read_map(1,0);assert len(a)==128 and a[1,0,1,3]==4
    c.switch(2,2);assert c.profile()['layer']==2
    c.write_all({(1,0,1,3):(4,5),(2,2,16,0):(0xFFFF,0x10E9)})
    assert c.read_key(1,0,1,3)==5 and c.read_key(2,2,16,0)==0x10E9 and not c.nv()['dirty']
    c.write_all({(1,1,1,0):(0xFFFF,0x106F),(1,1,16,1):(0xFFFF,0x1070),
                 (1,1,6,7):(0xFFFF,0x10EA)})
    assert c.read_key(1,1,1,0)==0x106F and c.read_key(1,1,16,1)==0x1070
    assert c.read_key(1,1,6,7)==0x10EA and not c.nv()['dirty']
    # Exercise all 28 native actions through physical and rotary coordinates.
    # Use unique coordinates across all 9 maps, then save and verify each map.
    batch={}
    for i,v in enumerate(MEDIA_ORDER):
        p,l=1+(i//4)//3,(i//4)%3
        for r,col in (PHYSICAL[20+i%4],ROT_POS[i%4]):
            k=(p,l,r,col); batch[k]=(c.read_key(*k),v)
    c.write_all(batch)
    assert all(c.read_key(*k)==v for k,(_,v) in batch.items())
    assert not c.nv()['dirty']
    # Profile/Fn actions on real switches including encoder push, all nine maps.
    controls={}
    for p in range(1,4):
        for l in range(3):
            for pos,v in zip(PHYSICAL[:4]+((0,7),(15,6)),CONTROL_ORDER):
                key=(p,l,*pos);controls[key]=(c.read_key(*key),v)
    c.write_all(controls)
    assert all(c.read_key(*k)==v for k,(_,v) in controls.items())
    previous=bytearray(t.rpc(0x68));previous[25:28]=bytes(3)
    c.caps=decode_profile(previous)
    assert c.caps['consumer_full'] and not c.caps['profile_direct']
    try:c.set_key(1,0,1,3,0x3001)
    except ProtocolError:pass
    else:raise AssertionError('Legacy firmware accepted direct profile action')
    c.profile()
    try:c.set_key(1,0,16,0,0x2002)
    except ProtocolError:pass
    else:raise AssertionError('Rotary accepted momentary Fn_1')
    prior=bytearray(t.rpc(0x68));prior[22:28]=bytes(6)
    assert decode_profile(prior)['brightness'] and not decode_profile(prior)['consumer_full']
    c.caps=decode_profile(prior)
    try:c.set_key(1,0,1,3,0x1192)
    except ProtocolError:pass
    else:raise AssertionError('CC01 firmware accepted extended media')
    old=bytearray(t.rpc(0x68));old[19:28]=bytes(9)
    assert not decode_profile(old)['brightness']
    c.caps=decode_profile(old)
    try:c.set_key(1,1,1,0,0x1070)
    except ProtocolError:pass
    else:raise AssertionError('Old firmware accepted brightness')
    c.profile()
    try:c.write_all({(1,0,1,3):(4,6)})
    except ProtocolError:pass
    else:raise AssertionError('conflict was not rejected')
    c.factory();assert c.profile()['profile']==1 and c.read_key(1,0,1,3)==4 and c.read_key(2,2,16,0)==0xFFFF
    assert c.read_key(1,1,1,0)==0xFFFF and c.read_key(1,1,6,7)==0xFFFF and c.read_key(1,1,16,1)==0xFFFF
    assert any(k=='factory_done' and v==1152 for k,v in events)
    d=Decoder();payload=b'[MATRIX_RAW] PRESS R1 S3';pkt=(b'\xA5\x5A\x01\x03\x00\x00'+bytes((len(payload),0))+payload).ljust(64,b'\x00')
    assert d.feed(pkt)==[payload.decode()]
    assert decode_snapshot(t.rpc(0x6B))==set()
    assert c.caps['socd'] and len(c.socd_read_all())==120
    assert all(cfg==SOCD_EMPTY for cfg,flags in c.socd_read_all().values())
    cfg=(1,0,1,3,1,0,3,3,0)
    for mode in range(5):
        new=cfg[:-1]+(mode,);assert c.socd_set(119,new)[0]==new
        assert c.socd_get(119)[0]==new and not c.nv()['dirty']
    c.socd_set(119,cfg)
    try:c.socd_set(0,cfg)
    except ProtocolError:pass
    else:raise AssertionError('Overlapping group accepted')
    c.socd_clear(119);assert c.socd_get(119)[0]==SOCD_EMPTY
    c.socd_set(1,cfg);c.socd_clear(255)
    assert all(item[0]==SOCD_EMPTY for item in c.socd_read_all().values())
    legacy=bytearray(t.rpc(0x68));legacy[28:31]=bytes(3);c.caps=decode_profile(legacy)
    try:c.socd_get(0)
    except ProtocolError:pass
    else:raise AssertionError('Legacy firmware accepted SOCD')
    c.profile();c.socd_set(0,cfg);c.factory()
    assert c.socd_get(0)[0]==SOCD_EMPTY and c.read_key(1,0,16,0)==0x1070 and c.read_key(3,0,9,5)==0x2002
    assert c.caps['macro'] and all(c.macro_info(i)==0 for i in range(10))
    assert all(valid_action(v,0,False,True,True,True,True) and not valid_action(v,0,True,True,True,True,True) for v in MACRO_ACTIONS)
    steps=macro_parse('# comment\nFIXED 100 PRESS 0x0004\nRANDOM 500 RELEASE 0004\nFIXED 0 NONE 0000')
    assert macro_parse(macro_text(steps))==steps
    for i in range(10):
        full=(steps*60);assert c.macro_write(i,full)==full and c.macro_info(i)==180
    assert c.macro_set_count(0,2)==steps[:2]
    assert c.macro_write_step(0,2,(0,65535,1,0x10E9))[-1]==(0,65535,1,0x10E9)
    assert c.macro_write_step(0,2,MACRO_EMPTY,True)[-1]==MACRO_EMPTY
    assert c.macro_delete(0)==[] and c.macro_info(0)==0
    assert c.macro_status(True)==(255,0,0,255)
    c.write_all({(1,0,1,3):(4,0x5001)});assert c.read_key(1,0,1,3)==0x5001
    legacy=bytearray(t.rpc(0x68));legacy[31]=0;c.caps=decode_profile(legacy)
    try:c.macro_info(0)
    except ProtocolError:pass
    else:raise AssertionError('Legacy firmware accepted Macro API')
    c.profile();c.factory();assert all(c.macro_info(i)==0 for i in range(10))
    assert macro_key_value('A')==4 and macro_key_value('1')==0x1E and macro_key_value('0004  A')==4
    assert macro_key_value('0x10E9')==0x10E9 and macro_key_value('Num +')==0x57
    assert macro_tap_steps('Ctrl+C',0,100,50)==[(0,100,1,0xE0),(0,0,1,6),(0,50,2,6),(0,0,2,0xE0)]
    assert macro_tap_steps('00E0 + 0006',1,200,70)==[(1,200,1,0xE0),(0,0,1,6),(0,70,2,6),(0,0,2,0xE0)]
    assert macro_chord('0004  A + 0005  B')==[4,5]
    for bad in ('Ctrl+Ctrl','0001','5001','Fn','Ctrl+10E9','Ctrl+'):
        try:macro_tap_steps(bad,0,10,10)
        except ValueError:pass
        else:raise AssertionError('Invalid chord accepted: '+bad)
    visual=macro_tap_steps('A',0,100,50)+[(1,200,0,0)]+macro_tap_steps('Ctrl+C',0,10,30)
    assert c.macro_write(0,visual)==visual and c.macro_read(0)==visual
    dfu_selftest()
    modtap_selftest()
    toggle_selftest()
    rgb_selftest()
    fx_selftest()
    rgb_boost_selftest()
    rgb_persist_selftest()
    rgb_power_selftest()
    rgb_dual_selftest()
    rgb_independent_selftest()
    rgb_profile_selftest()
    dfu_window_selftest()
    rgb_apply_save_selftest()
    nkro_app_selftest()
    lock_app_selftest()
    battery_recorder_selftest()
    print('[KEYBOARD_TEST_SELFTEST] PASS: prior features + 10x180 Macro, visual key/chord/delay builder, transaction, reset simulation')


def dfu_selftest():
    # Synthetic unsigned MCUboot-like data for DEMO protocol tests only.
    def wrap(image,version):
        return struct.pack('<4sIIII32s',b'KDF1',DFU_TARGET,len(image),version,version,hashlib.sha256(image).digest())+bytes(64)+image
    def sample(version,flags=DFU_IMAGE_F_ROM_FIXED,load=DFU_PRIMARY_START,header_version=None):
        v=(version if header_version is None else header_version).to_bytes(4,'big')
        image=struct.pack('<IIHHIIBBHI',0x96F3B83D,load,32,0,32,flags,*v)+bytes(4)+bytes(range(32))+struct.pack('<HH',0x6907,8)+b'TLV!'
        return wrap(image,version)
    version=0x0002050F
    data=sample(version);pkg=dfu_package(data);assert pkg['release']==version and pkg['flags']==0x100 and pkg['load']==0x10000
    assert dfu_package(sample(version,0,0))['flags']==0
    bad_flags=(1,4,8,16,32,0x104,0x200,0x400,0x800,0x80000000)
    bad_packages=[data[:-1],data[:116]+bytes(len(data)-116),b'BAD!'+data[4:]]
    bad_packages += [sample(version,f) for f in bad_flags]
    bad_packages += [sample(version,0x100,0x102000),sample(version,0,0x10000),sample(version,header_version=version+1)]
    bad_packages += [wrap(pkg['image'][:-1],version),wrap(pkg['image']+b'\xff'*32,version)]
    for bad in bad_packages:
        try:dfu_package(bad)
        except ProtocolError:pass
        else:raise AssertionError('Bad KDF accepted')
    t=DemoTransport();c=Client(t);d=c.dfu_info();assert d['confirmed'] and d['state']==0 and not d['downgrade']
    assert dfu_package_notice(pkg,d).startswith('UPGRADE')
    assert dfu_package_notice(dfu_package(sample(d['release'])),d).startswith('SAME VERSION')
    assert dfu_package_notice(dfu_package(sample(d['release']-1)),d).startswith('INCOMPATIBLE VERSION')
    assert dfu_package_notice(pkg,dict(d,idle=False)).startswith('Release all keys')
    event=threading.Event();event.set();c.dfu_upload(data,event);assert c.dfu_info()['state']==0
    event.clear();c.dfu_upload(data,event);assert c.dfu_info()['state']==3
    c.dfu_abort();assert c.dfu_info()['state']==0
    class LostAfterVerify(DemoTransport):
        def __init__(self):
            super().__init__();self.clear_on_status=False
        def rpc(self,cmd,args=(),**kw):
            if cmd==0xD0 and self.clear_on_status:
                self.clear_on_status=False
                super().rpc(0xD6)
            result=super().rpc(cmd,args,**kw)
            if cmd==0xD4:self.clear_on_status=True
            return result
    lost=Client(LostAfterVerify())
    try:lost.dfu_upload(data,event)
    except ProtocolError as e:assert 'no longer active' in str(e)
    else:raise AssertionError('Lost staged session reported success')
    assert lost.dfu_info()['state']==0
    c.dfu_upload(data,event);c.dfu_test();assert c.dfu_info()['swap']==2
    c.dfu_reboot();d=c.dfu_info();assert not d['confirmed'] and d['trial'] and d['release']==0x0002050F
    c.dfu_reboot();d=c.dfu_info();assert d['confirmed'] and d['release']==0x0002050E
    c.dfu_upload(data,event);c.dfu_test();c.dfu_reboot();c.dfu_confirm();assert c.dfu_info()['confirmed']
    def refused(blob):
        try:c.dfu_upload(blob,event)
        except ProtocolError:pass
        else:raise AssertionError('Ineligible update accepted')
        assert c.dfu_info()['state']==0 and not c.dfu_info()['manifest']
    refused(data)  # same version
    old=sample(DFU_MIN_RELEASE)
    assert dfu_package_notice(dfu_package(old),c.dfu_info()).startswith('DOWNGRADE BLOCKED')
    refused(old)   # 0.2.5.15 still upgrade-only
    # Migrate via upgrade to the real bidirectional release, then test a
    # downgraded trial, rollback, permanent downgrade and upgrade again.
    new=sample(0x00020510)
    c.dfu_upload(new,event);c.dfu_test();c.dfu_reboot();d=c.dfu_info()
    assert d['downgrade'] and not d['confirmed'] and d['trial'] and d['release']==0x00020510
    c.dfu_confirm();d=c.dfu_info();assert d['confirmed'] and d['downgrade']
    assert dfu_package_notice(pkg,d).startswith('DOWNGRADE -')
    assert dfu_update_error(pkg,dict(d,storage=False)) is not None
    assert dfu_update_error(pkg,dict(d,confirmed=False)) is not None
    assert dfu_update_error(pkg,dict(d,reboot=True)) is not None
    assert dfu_update_error(pkg,dict(d,capacity=pkg['size']-1)) is not None
    assert dfu_update_error(pkg,dict(d,downgrade=False)) is not None
    refused(new);refused(sample(DFU_MIN_RELEASE-1))
    c.dfu_upload(data,event);c.dfu_test();c.dfu_reboot();d=c.dfu_info()
    assert d['release']==version and d['trial'] and not d['confirmed'] and not d['downgrade']
    c.dfu_reboot();d=c.dfu_info();assert d['release']==0x00020510 and d['confirmed'] and d['downgrade']
    c.dfu_upload(data,event);c.dfu_test();c.dfu_reboot();c.dfu_confirm();d=c.dfu_info()
    assert d['release']==version and d['confirmed'] and not d['downgrade']
    refused(old)
    c.dfu_upload(new,event);c.dfu_test();c.dfu_reboot();c.dfu_confirm();d=c.dfu_info()
    assert d['release']==0x00020510 and d['downgrade'] and d['confirmed']
    # Repeatable tests between two images with bidirectional capabilities.
    next_image=sample(0x00020511)
    c.dfu_upload(next_image,event);c.dfu_test();c.dfu_reboot();c.dfu_confirm()
    c.dfu_upload(new,event);c.dfu_test();c.dfu_reboot();c.dfu_confirm()
    assert c.dfu_info()['release']==0x00020510 and c.dfu_info()['confirmed']
    # Unknown reserved status flags are still refused.
    raw=bytearray(t.dfu_rpc(0xD0,()));raw[9]|=0x80
    try:dfu_decode(bytes(raw),0xD0)
    except ProtocolError:pass
    else:raise AssertionError('Reserved flag accepted')
    print('[USB_DFU_APP_SELFTEST] PASS: signed-package structure, upgrade, downgrade, floor, legacy capability, same-version, demo abort/trial/revert/confirm')


def modtap_selftest():
    t=DemoTransport();t.dfu_release=MT_RELEASE;c=Client(t);c.connect();assert c.mt_supported
    cfg=mt_entry(1,0,4,5,mt_key_value('Shift'),mt_key_value('Space'),200,1)
    assert mt_fields(cfg)==(1,0,4,5,0xE1,0x2C,200,1)
    assert c.mt_set(0,cfg)==cfg and c.mt_get(0)==cfg and c.mt_info()['count']==1
    assert c.read_key(1,0,4,5)==0x2C
    def rejected(fn):
        try:fn()
        except (ProtocolError,ValueError):return
        raise AssertionError('Invalid Mod Tap request accepted')
    rejected(lambda:c.mt_set(1,cfg));rejected(lambda:mt_entry(1,0,16,0,0xE1,0x2C,200,1));rejected(lambda:mt_key_value('10E9'));rejected(lambda:mt_entry(1,0,4,5,0xE1,0x2C,0,1))
    g=(1,0,4,5,1,0,1,3,0);rejected(lambda:c.socd_set(0,g))
    c.mt_clear(0);c.socd_set(0,g);rejected(lambda:c.mt_set(0,cfg));c.socd_clear(0)
    c.mt_set(0,cfg);c.mt_set(127,mt_entry(3,2,4,5,0xE0,0x28,500,0));assert c.mt_read_all()[127]!=MT_EMPTY
    t.dfu_release=0x00020510;assert not c.nv()['modtap'];rejected(lambda:c.mt_get(0))
    t.dfu_release=MT_RELEASE;assert c.nv()['modtap'] and c.mt_get(0)==cfg
    c.factory();assert all(e==MT_EMPTY for e in c.mt_read_all().values())
    c.mt_set(0,cfg);c.mt_clear(255);assert c.mt_info()['count']==0
    print('[MODTAP_APP_SELFTEST] PASS: MT01 capability, slots, click/hold, readback, conflicts, clear and reset simulation')


def toggle_selftest():
    t=DemoTransport();t.dfu_release=TG_RELEASE;c=Client(t);c.connect();assert c.tg_supported and c.mt_supported
    cfg=tg_entry(1,0,1,3,tg_key_value('A'));assert tg_fields(cfg)==(1,0,1,3,4)
    assert c.tg_set(0,cfg)==(cfg,False) and c.tg_get(0)==(cfg,False) and c.tg_info()['count']==1
    def rejected(fn):
        try:fn()
        except (ProtocolError,ValueError):return
        raise AssertionError('Invalid Toggle request accepted')
    rejected(lambda:c.tg_set(1,cfg));rejected(lambda:tg_entry(1,0,16,0,4));rejected(lambda:tg_key_value('10E9'))
    rejected(lambda:c.mt_set(0,mt_entry(1,0,1,3,0xe1,4,200,1)))
    g=(1,0,1,3,1,0,2,3,0);rejected(lambda:c.socd_set(0,g))
    t.tg_active.add(0);assert c.tg_get(0)==(cfg,True) and c.tg_info()['active']==1 and not c.dfu_info()['idle']
    c.tg_release_all();assert c.tg_get(0)==(cfg,False) and c.dfu_info()['idle']
    c.tg_clear(0);c.mt_set(0,mt_entry(1,0,1,3,0xe1,4,200,1));rejected(lambda:c.tg_set(0,cfg));c.mt_clear(0)
    c.socd_set(0,g);rejected(lambda:c.tg_set(0,cfg));c.socd_clear(0)
    c.tg_set(0,cfg);c.tg_set(127,tg_entry(3,2,4,5,0x2c));assert c.tg_read_all()[127][0]!=TG_EMPTY
    t.dfu_release=MT_RELEASE;assert not c.nv()['toggle'];rejected(lambda:c.tg_get(0))
    t.dfu_release=TG_RELEASE;assert c.nv()['toggle'] and c.tg_get(0)==(cfg,False)
    c.factory();assert all(e==(TG_EMPTY,False) for e in c.tg_read_all().values())
    c.tg_set(0,cfg);c.tg_clear(255);assert c.tg_info()['count']==0
    print('[TOGGLE_APP_SELFTEST] PASS: TG01, slot readback, conflict, Release All, legacy compatibility, reset simulation')


def rgb_selftest():
    assert tuple(map(len,RGB_MAPS))==(66,64,34),tuple(map(len,RGB_MAPS))
    assert RGB_ROWS[0][0][4]=='F1' and RGB_ROWS[1][0][0]=='F9' and RGB_ROWS[2][5][2]=='AI-PM LED1'
    t=DemoTransport();t.dfu_release=RGB_RELEASE;c=Client(t);c.connect();assert c.rgb_supported
    assert c.rgb_run(0xE1)['media']==0x6f
    for chip,sw,g in ((0,5,1),(1,1,1),(2,3,6)):
        d=c.rgb_run(0xE2,(chip,sw,g,255,0,0));assert d['lit'] and not d['dark'] and not c.dfu_info()['idle']
        assert c.rgb_run(0xE3)['dark'] and c.dfu_info()['idle']
    c.rgb_run(0xE2,(2,6,6,0,255,0));t.rgb_deadline=time.monotonic()-1;assert c.rgb_cmd(0xE0)['dark']
    for bad in ((2,7,1,255,0,0),(0,1,7,255,0,0),(0,1,1,0,0,0)):
        try:c.rgb_run(0xE2,bad)
        except ProtocolError:pass
        else:raise AssertionError('Invalid RGB request accepted')
    c.rgb_run(0xE2,(0,1,1,255,255,255));c.factory();assert c.rgb_cmd(0xE0)['dark']
    t.dfu_release=TG_RELEASE;c.nv();assert not c.rgb_supported
    try:c.rgb_cmd(0xE0)
    except ProtocolError:pass
    else:raise AssertionError('Legacy RGB accepted')
    assert len(RGB_SCAN)==162 and [rgb_scope_count(x) for x in (1,2,4,7)]==[66,64,32,162]
    t.dfu_release=RGB_RELEASE;c.nv();assert c.rgb_supported and not c.rgb_static_supported
    try:c.rgb_cmd(0xE4,(7,255,255,255,10))
    except ProtocolError:pass
    else:raise AssertionError('Static accepted without RS01')
    t.dfu_release=RGB_STAGE2_RELEASE;c.nv();assert c.rgb_static_supported
    for scope in (1,2,4,7):
        args=rgb_static_args(scope,(255,128,64),10)
        d=c.rgb_run(0xE4,args);assert d['mode']==1 and d['count']==rgb_scope_count(scope) and d['lit'] and not c.dfu_info()['idle']
        assert c.rgb_run(0xE3)['dark'] and c.dfu_info()['idle']
    for bad in ((0,255,0,0,10),(8,255,0,0,10),(7,255,0,0,26),(7,0,0,0,10),(7,1,0,0,1)):
        try:c.rgb_run(0xE4,bad)
        except ProtocolError:pass
        else:raise AssertionError('Invalid static accepted')
    c.rgb_run(0xE4,(7,255,255,255,25));t.rgb_deadline=time.monotonic()-1;assert c.rgb_cmd(0xE0)['dark']
    c.rgb_run(0xE4,(7,255,0,0,10));c.factory();assert c.rgb_cmd(0xE0)['dark']
    event=threading.Event();seen=[]
    def emit(kind,val):
        if kind=='rgb_scan_progress':seen.append(val);event.set()
    c.emit=emit;c.rgb_scan(7,(255,0,0),False,200,event)
    assert len(seen)==1 and seen[0][1]==162 and c.rgb_cmd(0xE0)['dark']
    c.rgb_run(0xE4,(7,255,0,0,10),event);assert c.rgb_cmd(0xE0)['dark']
    event.clear();c.emit=lambda *a:None
    try:c.rgb_run(0xE5,(0,1,26,0,0))
    except ProtocolError:pass
    else:raise AssertionError('Multi accepted on old firmware')
    t.dfu_release=RGB_FIX_RELEASE;c.nv();assert c.rgb_cmd(0xE0)['multi']
    for chip in range(3):
        for count in RGB_MULTI_COUNTS:
            for rgb in ((26,0,0),(0,255,0),(0,0,64),(255,255,255)):
                d=c.rgb_run(0xE5,rgb_multi_args(chip,count,rgb));assert d['mode']==2 and d['count']==count and d['rgb']==rgb and not c.dfu_info()['idle']
                assert c.rgb_run(0xE3)['dark'] and c.dfu_info()['idle']
    for args in ((3,1,26,0,0),(0,3,26,0,0),(0,17,255,0,0),(0,1,0,0,0)):
        try:c.rgb_run(0xE5,args)
        except ProtocolError:pass
        else:raise AssertionError('Invalid multi accepted')
    c.rgb_run(0xE5,(0,16,255,0,0));t.rgb_deadline=time.monotonic()-1;assert c.rgb_cmd(0xE0)['dark']
    event.set();c.rgb_static((0,2,26,0,0),event,cmd=0xE5);assert c.rgb_cmd(0xE0)['dark']
    assert dfu_release_text(RGB_FIX_RELEASE)=='0.2.5.21' and '0.2.5.20.1' in dfu_display_release(RGB_FIX_RELEASE)
    print('[RGB_MULTI_APP_SELFTEST] PASS: 3 drivers, 5 counts, matched/raw PWM, capability, off/timeout/cancel, signed label')
    print('[RGB_APP_SELFTEST] PASS: RG01/RS01 capability, 162 positions, static scope/PWM/timeout, scan cancel, DFU gate, reset simulation')


def fx_selftest():
    assert len(FX_PIXELS)==162 and len(FX_PIXEL_SET)==162
    t=DemoTransport();t.dfu_release=RGB_FIX_RELEASE;c=Client(t);c.connect();assert not c.fx_supported
    try:c.fx_cmd(0xE7)
    except ProtocolError:pass
    else:raise AssertionError('Legacy FX capability')
    t.dfu_release=FX_RELEASE;c.connect();assert c.fx_supported and c.fx_cmd(0xE7)['state']==0
    for mode in range(1,8):
        args=fx_args(mode,7,25,(255,128,0),2000,0,30)
        d=c.fx_set(args);assert d['mode']==mode and d['state']==2 and d['fps']==30 and d['pct']==25
        assert c.rgb_cmd(0xE0)['mode']==3 and not c.dfu_info()['idle']
    try:c.fx_set(fx_args(1,7,5,(255,0,0),2000,1,30))
    except ProtocolError:pass
    else:raise AssertionError('Clock change while active accepted')
    try:c.rgb_cmd(0xE2,(0,1,1,255,0,0))
    except ProtocolError:pass
    else:raise AssertionError('Legacy and FX simultaneous ownership')
    pixel=next(iter(FX_PIXELS.values()));c.fx_pixel(pixel,(255,0,64));assert t.fx_pixels[pixel]==(255,0,64)
    c.fx_bind(pixel,(0,0),(2,2));assert t.fx_bindings[pixel]==(0,0,2,2)
    c.fx_bind(pixel,(255,255),(0,0));assert t.fx_bindings[pixel]==(255,255,0,0)
    for fn in (lambda:fx_args(1,7,101,(255,0,0),2000,0,30),lambda:fx_args(1,7,5,(255,0,0),2000,0,31),lambda:fx_pixel_args((2,2,3),(255,0,0)),lambda:fx_bind_args(pixel,(16,0),(0,0))):
        try:fn()
        except ValueError:pass
        else:raise AssertionError('Invalid FX input accepted')
    assert c.rgb_run(0xE3)['dark'] and c.fx_cmd(0xE7)['state']==0 and c.dfu_info()['idle']
    c.fx_set(fx_args(1,1,5,(255,0,0),2000,1,15));t.fx_deadline=time.monotonic()-1;assert c.fx_cmd(0xE7)['state']==0
    c.rgb_run(0xE4,(7,255,0,0,5))
    try:c.fx_set(fx_args(1,1,5,(255,0,0),2000,0,15))
    except ProtocolError:pass
    else:raise AssertionError('FX accepted during legacy RGB')
    c.rgb_run(0xE3)
    try:fx_decode(bytes(32),0xE7)
    except ProtocolError:pass
    else:raise AssertionError('Invalid FX signature accepted')
    t.dfu_release=PHYSICAL_FX_RELEASE;c.connect()
    assert c.fx_cmd(0xE7)['cap']==100 and c.rgb_cmd(0xE0)['cap']==100
    assert c.fx_set(fx_args(1,7,100,(255,128,0),2000,0,30))['pct']==100
    c.rgb_run(0xE3);assert c.rgb_run(0xE4,rgb_static_args(7,(255,255,255),100))['brightness']==100
    c.rgb_run(0xE3)
    print('[RGB_100_APP_SELFTEST] PASS: v23 cap 100, legacy cap 25, static/effect, reject 101')
    print('[RGB_FX_APP_SELFTEST] PASS: FX01, 7 modes, legacy interlock, limits, pixel/bind, timeout, DFU idle, Off')

def rgb_boost_selftest():
    t=DemoTransport();c=Client(t)
    for release,gcc,cap in ((RGB_FIX_RELEASE,4,25),(PHYSICAL_FX_RELEASE,4,100),(RGB_BOOST_RELEASE,8,100),(RGB_PERSIST_RELEASE,16,100)):
        t.dfu_release=release;c.connect()
        d=c.rgb_cmd(0xE0);assert d['gcc']==gcc and d['cap']==cap
        d=c.rgb_run(0xE2,(0,1,1,255,0,0));assert d['gcc']==gcc and d['lit']
        c.rgb_run(0xE3)
        d=c.rgb_run(0xE4,rgb_static_args(7,(255,0,0),cap,cap));assert d['gcc']==gcc and d['brightness']==cap
        c.rgb_run(0xE3)
        d=c.rgb_run(0xE5,rgb_multi_args(2,16,(255,0,0)));assert d['gcc']==gcc and d['count']==16
        c.rgb_run(0xE3)
        if release>=FX_RELEASE:
            c.fx_set(fx_args(5,7,100,(0,0,255),3000,0,30))
            d=c.rgb_cmd(0xE0);assert d['gcc']==gcc and d['mode']==3
            assert c.fx_cmd(0xE7)['fps']==30 and c.fx_cmd(0xE7)['pct']==100
            assert c.rgb_run(0xE3)['dark']
    raw=bytearray(t.rgb_rpc(0xE0,()));raw[14]=255
    try:rgb_decode(raw,0xE0)
    except ProtocolError:pass
    else:raise AssertionError('Unsupported GCC accepted')
    print('[RGB_BOOST_APP_SELFTEST] PASS: GCC 4/8/16, legacy cap 25/100, single/static/multi/FX status, 30 FPS config, reject unknown GCC')

def rgb_persist_selftest():
    assert rgb_static_load(7,(255,255,255),100)==148410
    assert rgb_static_load(7,(255,0,0),100)==49470
    assert rgb_static_load(7,(255,255,255),49)<=RGB_LOAD_LIMIT
    t=DemoTransport();t.dfu_release=RGB_PERSIST_RELEASE;c=Client(t);c.connect()
    for mode in range(1,8):
        c.fx_set(fx_args(mode,7,100,(0,0,255),3000,0,30))
        t.fx_deadline=time.monotonic()-3600;t.fx_started=time.monotonic()-3600
        assert c.fx_cmd(0xE7)['state']==2 and c.fx_cmd(0xE7)['frames']>100000
        assert not c.dfu_info()['idle']
    assert c.rgb_run(0xE3)['dark'] and c.dfu_info()['idle']
    try:c.rgb_run(0xE4,(7,255,255,255,100))
    except ProtocolError:pass
    else:raise AssertionError('Over-limit diagnostic accepted')
    assert c.rgb_run(0xE4,(7,255,0,0,100))['lit']
    t.rgb_deadline=time.monotonic()-1;assert c.rgb_cmd(0xE0)['dark']
    c.rgb_run(0xE5,(0,2,255,0,0));t.rgb_deadline=time.monotonic()-1;assert c.rgb_cmd(0xE0)['dark']
    t.dfu_release=RGB_BOOST_RELEASE;c.connect();c.fx_set(fx_args(1,7,100,(255,0,0),3000,0,30))
    t.fx_deadline=time.monotonic()-1;assert c.fx_cmd(0xE7)['state']==0
    print('[RGB_PERSIST_APP_SELFTEST] PASS: GCC16, all 7 modes persist, legacy timeout, diagnostic load gate, OFF/DFU')

def rgb_power_selftest():
    t=DemoTransport();t.dfu_release=RGB_POWER_RELEASE;c=Client(t);c.connect()
    p=c.fx_power();assert (p['reverse'],p['timeout'],p['pct'],p['down'],p['up'])==(0,60,15,1000,300)
    c.fx_set(fx_args(4,7,80,(255,0,0),8000,1,30))
    assert c.fx_power(power_args(1,90,15,1000,300,True))['saved']
    assert c.fx_power()['reverse']==1 and c.fx_power()['timeout']==90
    assert c.fx_set(fx_args(4,7,80,(255,0,0),8000,0,30))['fast']==0
    assert c.fx_cmd(0xE7)['state']==2
    assert c.rgb_run(0xE3)['dark']
    print('[RGB_POWER_APP_SELFTEST] PASS: RX01 settings and direction, live I2C switch, explicit Off')

def rgb_dual_selftest():
    t=DemoTransport();t.dfu_release=RGB_DUAL_RELEASE;t.lighting_defaults();c=Client(t);c.connect()
    assert c.fx_keypress()['args']==KEYPRESS_DEFAULT
    c.fx_keypress(keypress_args(False,2,4,(3,4,5)))
    c.fx_set(fx_args(3,7,63,(1,2,3),9000,1,30));c.fx_power(power_args(1,123,15,1000,300))
    pixel=next(iter(FX_PIXELS.values()));c.fx_pixel(pixel,(12,34,56));c.fx_bind(pixel,(255,255),(0,0))
    assert c.fx_pixel_read(pixel)['rgb']==(12,34,56) and c.fx_pixel_read(pixel)['binding']==2
    assert c.fx_lighting(1)['saved'];t.lighting_reboot();assert c.fx_lighting()['args'][0]==3 and c.fx_keypress()['args']==(0,2,4,3,4,5) and c.fx_power()['reverse']==1
    assert c.fx_pixel_read(pixel)['rgb']==(12,34,56)
    c.rgb_run(0xE3);c.fx_lighting(1);t.lighting_reboot();assert not c.fx_lighting()['enabled']
    assert c.fx_lighting(2)['saved'];assert c.fx_keypress()['args']==KEYPRESS_DEFAULT and c.fx_lighting()['args'][0]==4 and c.fx_power()['timeout']==60
    assert c.fx_pixel_read(pixel)['rgb']==(0,0,0) and c.fx_pixel_read(pixel)['binding']==0
    c.fx_keypress(keypress_args(True,2,0,(1,2,3)));c.fx_lighting(1);c.factory();t.lighting_reboot();assert c.fx_keypress()['args']==KEYPRESS_DEFAULT
    print('[RGB_DUAL_APP_SELFTEST] PASS: KL01/RL01/PX01, all settings save/reload, saved Off, RGB/factory defaults')

def rgb_independent_selftest():
    t=DemoTransport();t.dfu_release=RGB_INDEPENDENT_RELEASE;t.lighting_defaults();c=Client(t);c.connect()
    off=fx_args(0,7,80,(255,0,0),8000,1,30)
    c.fx_set(off);assert c.fx_lighting()['enabled'] and c.fx_lighting()['args']==off and c.fx_cmd(0xE7)['state']==2
    c.fx_keypress(keypress_args(True,2,4,(255,255,255)));assert c.fx_lighting()['args']==off
    assert c.fx_lighting(1)['saved'];t.lighting_reboot();assert c.fx_lighting()['enabled'] and c.fx_lighting()['args']==off
    saved=t.lighting_saved;assert c.dfu_prepare()['idle'] and t.paused and c.fx_lighting()['enabled'] and c.fx_lighting()['saved']
    c.dfu_restore();assert not t.paused and t.fx_active() and t.lighting_saved==saved
    c.dfu_prepare();c.dfu_abort();assert not t.paused and t.fx_active()
    c.rgb_run(0xE3);assert not c.fx_lighting()['enabled'];c.fx_lighting(1);t.lighting_reboot();assert not t.fx_active()
    c.dfu_prepare();c.dfu_restore();assert not t.fx_active()
    for version in (RGB_POWER_RELEASE,RGB_DUAL_RELEASE):
        t=DemoTransport();t.dfu_release=version
        if version>=RGB_DUAL_RELEASE:t.lighting_defaults()
        c=Client(t);c.connect();args=fx_args(4,7,80,(255,0,0),8000,1,30);c.fx_set(args)
        assert c.dfu_prepare()['idle'];c.dfu_restore();assert c.fx_cmd(0xE7)['mode']==4
    print('[RGB_INDEPENDENT_APP_SELFTEST] PASS general OFF, overlay speed, persistence, native pause/restore, v26/v27 fallback')

def rgb_profile_selftest():
    t=DemoTransport();t.dfu_release=RGB_PROFILE_RELEASE;t.lighting_defaults();t.profile_init();c=Client(t);c.connect()
    p1=fx_args(4,7,55,(3,4,5),7000,1,30);p2=fx_args(0,7,80,(1,2,3),8000,1,30)
    c.fx_set(p1);c.fx_keypress(keypress_args(True,2,4,(10,20,30)));c.fx_power(power_args(1,111,15,1000,300))
    pixel=next(iter(FX_PIXELS.values()));c.fx_pixel(pixel,(7,8,9));c.fx_bind(pixel,(255,255),(0,0))
    assert c.fx_lighting(1)['saved_mask']==1
    c.switch(2,AUTO);assert c.fx_lighting()['args'][2]==80 and c.fx_power()['timeout']==111 and c.fx_power()['reverse']==0
    c.fx_set(p2);c.fx_keypress(keypress_args(True,1,0,(1,2,3)))
    assert c.fx_pixel_read(pixel)['rgb']==(0,0,0)
    c.switch(1,AUTO);assert c.fx_lighting()['args']==p1 and c.fx_keypress()['args'][2]==4 and c.fx_pixel_read(pixel)['rgb']==(7,8,9)
    c.edit_profile=2
    try:c.fx_set(p2)
    except ProtocolError:pass
    else:raise AssertionError('Stale profile write accepted')
    c.edit_profile=None;assert c.fx_lighting()['args']==p1
    c.switch(2,AUTO);assert c.fx_lighting()['args']==p2
    c.switch(3,AUTO);assert c.fx_lighting(3)['saved_mask']==7
    t.lighting_reboot();c.switch(2,AUTO);assert c.fx_lighting()['args']==p2 and c.fx_power()['timeout']==111
    assert c.dfu_prepare()['idle'];c.dfu_restore();assert c.fx_lighting()['args']==p2
    c.fx_lighting(2);assert c.fx_lighting()['args'][0]==4 and c.fx_power()['timeout']==111
    c.switch(1,AUTO);assert c.fx_lighting()['args']==p1
    c.factory();assert c.fx_lighting()['profile']==1
    for p in (1,2,3):
        c.switch(p,AUTO);assert c.fx_lighting()['args'][2]==80 and c.fx_keypress()['args']==KEYPRESS_DEFAULT and c.fx_power()['timeout']==60 and c.fx_pixel_read(pixel)['rgb']==(0,0,0)
    print('[RGB_PROFILE_APP_SELFTEST] PASS three independent profiles, RAM switch, save scope, stale write guard, shared standby, DFU, factory reset')

def rgb_apply_save_selftest():
    # Exercise real Client Apply/Save path. Inject explicit busy, dirty storage,
    # cross-profile switch, storage error, and ambiguous transport failure.
    class Probe(DemoTransport):
        def __init__(self):
            super().__init__();self.dfu_release=RGB_RESUME_RELEASE;self.lighting_defaults();self.profile_init()
            self.saves=0;self.busy_once=False;self.switch_before_save=False;self.fail_save=False;self.timeout_save=False
        def rpc(self,cmd,args=(),**kw):
            if cmd==0xED and args and args[0]==1:
                self.saves+=1
                if self.switch_before_save:
                    self.switch_before_save=False;self.profile_switch(3);self.p=3
                if self.timeout_save:raise TransportError('Injected timeout')
                if self.busy_once or self.fail_save:
                    code=-16 if self.busy_once else -5;self.busy_once=False
                    d=bytearray(super().rpc(cmd,(0,),**kw));d[20]=1;struct.pack_into('<i',d,16,code);return bytes(d)
            return super().rpc(cmd,args,**kw)
    t=Probe();events=[];c=Client(t,lambda *a:events.append(a));c.connect()
    p1=fx_args(1,7,50,(1,2,3),7000,1,30);p2=fx_args(0,7,80,(4,5,6),8000,1,30)
    c.apply_profile_rgb('fx_set',p1);assert t.saves==1 and c.fx_lighting()['saved_mask']==1
    c.apply_profile_rgb('fx_set',p1);assert t.saves==1 # identical verified Apply: no write
    c.switch(2,AUTO);t.busy_once=True
    c.apply_profile_rgb('fx_set',p2);assert t.saves==3 and not t.dirty
    keys=keypress_args(True,2,4,(7,8,9));c.apply_profile_rgb('fx_keypress',keys)
    assert c.fx_lighting()['saved_mask']==3
    t.lighting_reboot();assert c.fx_lighting()['args']==p2 and c.fx_keypress()['args']==keys
    c.switch(1,AUTO);assert c.fx_lighting()['args']==p1 and c.fx_keypress()['args']==KEYPRESS_DEFAULT
    c.apply_profile_rgb('fx_keypress',KEYPRESS_DEFAULT);assert c.fx_lighting()['saved_mask']==3
    t.fail_save=True;new=keypress_args(True,1,0,(11,12,13))
    try:c.apply_profile_rgb('fx_keypress',new)
    except ProtocolError as e:assert 'persistence not verified' in str(e)
    else:raise AssertionError('Failed save accepted')
    assert c.fx_keypress()['args']==new and not c.fx_lighting()['saved'];t.fail_save=False
    t.timeout_save=True;n=t.saves
    try:c.apply_profile_rgb('fx_keypress',new)
    except TransportError:pass
    else:raise AssertionError('Timeout accepted')
    assert t.saves==n+1;t.timeout_save=False
    t.switch_before_save=True
    try:c.apply_profile_rgb('fx_keypress',new)
    except ProtocolError:pass
    else:raise AssertionError('Cross-profile save accepted')
    assert 3 not in t.profile_disk
    for release in (RGB_PROFILE_RELEASE,RGB_INDEPENDENT_RELEASE):
        old=DemoTransport();old.dfu_release=release;old.lighting_defaults()
        if release==RGB_PROFILE_RELEASE:old.profile_init()
        cc=Client(old);cc.connect();cc.apply_profile_rgb('fx_set',p1)
        assert cc.fx_lighting()['saved']==(release==RGB_PROFILE_RELEASE)
    print('[RGB_APPLY_SAVE_APP_SELFTEST] PASS Apply/save/reboot, unchanged no-write, dirty/busy wait, storage failure, timeout no retry, stale profile guard, legacy behavior')

def dfu_window_selftest():
    # No Tk display or device needed; exercise actual App handoff logic.
    from types import SimpleNamespace
    from unittest.mock import patch
    class Window:
        def __init__(self,alive=True):self.alive=alive;self.lifted=False
        def winfo_exists(self):return self.alive
        def destroy(self):self.alive=False
        def deiconify(self):pass
        def lift(self):self.lifted=True
    def page(alive=True,dirty=False):return SimpleNamespace(win=Window(alive),dirty=dirty)
    def make_app():
        a=App.__new__(App);a.connected=True;a.busy=False;a.dfu_version_ok=True;a.dfu_opening=False;a.root=Window();a.dfu_page=None
        a.worker=SimpleNamespace(jobs=queue.Queue());a.drafts={};a.calls=[]
        for attr,_,_,_ in a.SETTINGS_PAGES:setattr(a,attr,None)
        a.job=lambda *args:a.calls.append(args)
        return a
    with patch(__name__+'.DFUPage',side_effect=lambda a:page()):
        a=make_app();a.rgb_page=page();a.macro_page=page(dirty=True);rgb=a.rgb_page;macro=a.macro_page
        with patch.object(messagebox,'askyesno',return_value=False) as ask:
            a.open_dfu();assert not a.dfu_page and a.rgb_page is rgb and a.macro_page is macro and not a.calls
            assert 'unsaved Macro' in ask.call_args.args[1]
        with patch.object(messagebox,'askyesno',return_value=True):
            a.open_dfu()
        assert a.dfu_page and not a.rgb_page and not a.macro_page and not rgb.win.alive and not macro.win.alive
        assert a.calls==[('dfu_info',)] and list(a.worker.jobs.queue)==[('macro_unwatch',()),('rgb_watch',(False,))]
        existing=a.dfu_page;a.open_dfu();assert existing.win.lifted and a.calls==[('dfu_info',)]
        a=make_app();a.drafts={(1,0,0,0):(4,5)};a.rgb_page=page(False);a.socd_page=page(False);a.dfu_page=page(False)
        with patch.object(messagebox,'askyesno',side_effect=AssertionError('stale windows must not prompt')):
            a.open_dfu()
        assert a.dfu_page and not a.rgb_page and not a.socd_page and a.drafts and a.calls==[('dfu_info',)]
        assert list(a.worker.jobs.queue)==[('socd_unwatch',()),('rgb_watch',(False,))]
        a=make_app();a.rgb_page=page();a.busy=True;a.open_dfu();assert a.rgb_page and not a.dfu_page and not a.calls
        a.busy=False
        def disconnect(*args,**kwargs):a.connected=False;return True
        with patch.object(messagebox,'askyesno',side_effect=disconnect):a.open_dfu()
        assert a.rgb_page and not a.dfu_page and not a.calls and not a.dfu_opening
        a=make_app();a.socd_page=page();a.mt_page=page();a.tg_page=page()
        with patch.object(messagebox,'askyesno',return_value=True):a.open_dfu()
        assert a.dfu_page and all(getattr(a,attr) is None for attr,_,_,_ in a.SETTINGS_PAGES)
        assert list(a.worker.jobs.queue)==[('socd_unwatch',()),('tg_unwatch',())]
    print('[DFU_WINDOW_SELFTEST] PASS editor handoff, cancel, stale windows, watches, busy/disconnect gates, drafts retained')


def lock_app_selftest():
    class Fake:
        def __init__(self):
            self.colors=[[4,4,4] for _ in range(3)];self.events=[]
        def rpc(self,cmd,args,**kw):
            assert cmd==0xF0
            op,p,*colors=args
            if op:self.colors[p-1]=list(colors)
            b=bytearray(32);b[:4]=b'LK\x01\xF0';b[4]=p;b[5:8]=bytes(self.colors[p-1]);b[8]=3;b[9]=100;b[10]=2
            return bytes(b)
        def emit(self,kind,value):self.events.append((kind,value))
    f=Fake()
    assert Client.lock_colors(f,1,(0,1,2))==(0,1,2)
    assert Client.lock_colors(f,2,(3,4,0))==(3,4,0)
    assert Client.lock_colors(f,3)==(4,4,4)
    assert Client.lock_colors(f,1)==(0,1,2)
    assert f.events[-1]==('lock_colors',(1,(0,1,2),3,2))
    try:Client.lock_colors(f,1,(0,5,2))
    except ProtocolError:pass
    else:raise AssertionError('invalid color accepted')
    print('[RGB_LOCK_APP_SELFTEST] PASS three profiles, five colors, 100% readback and validation')

def nkro_app_selftest():
    t=DemoTransport();t.dfu_release=NKRO_RELEASE;t.lighting_defaults();t.profile_init();c=Client(t);p=c.connect()
    assert p['nkro'] and c.nkro_status()['enabled']
    assert [action_name(v) for v in WIRELESS_CHANNEL_ACTIONS]==['BT1','BT2','BT3','BT4','RF (Reserved)']
    for v in WIRELESS_CHANNEL_ACTIONS:
        assert valid_action(v,1,wireless_channels=True)
        assert not valid_action(v,1)
        assert not valid_action(v,1,rotary=True,wireless_channels=True)
    assert '4014  BT1' in action_choices(1,wireless_channels=True)
    assert '4014  BT1' not in action_choices(1)
    assert valid_action(NKRO_TOGGLE,0,nkro=True) and not valid_action(NKRO_TOGGLE,0) and not valid_action(NKRO_TOGGLE,0,True,nkro=True)
    assert any('NKRO Toggle' in v for v in action_choices(0,nkro=True))
    t.nkro_wait=1;assert not c.nkro_set(False)['enabled'];assert t.nkro_writes==1
    c.nkro_set(False);assert t.nkro_writes==1
    c.switch(2,AUTO);c.switch(3,1);assert not c.nkro_status()['enabled']
    t.lighting_reboot();assert not c.nkro_status()['enabled']
    t.nkro_report=False;assert not c.nkro_set(True)['effective']
    t.nkro_report=True;assert c.nkro_status()['effective']
    t.nkro_fail=-5
    try:c.nkro_set(False)
    except ProtocolError:pass
    else:raise AssertionError('failed save claimed success')
    assert c.nkro_status()['enabled'];t.nkro_fail=0
    t.dfu_confirmed=False
    try:c.nkro_set(False)
    except ProtocolError:pass
    else:raise AssertionError('trial write accepted')
    t.dfu_confirmed=True;c.nkro_set(False);c.factory();assert c.nkro_status()['enabled']
    old=DemoTransport();old.dfu_release=RGB_RESUME_RELEASE;old.lighting_defaults();old.profile_init();cc=Client(old);assert not cc.connect()['nkro']
    print('[NKRO_APP_SELFTEST] PASS global preference, remap capability, pending save/readback, no-op, reboot, boot override, failure/DFU gates, factory reset and legacy')


def load_physical_map():
    filename='nRF54LM20A_RGB_Physical_Map_v1.0.json'
    here=Path(__file__).resolve().parent
    for path in (here/filename,here.parent/'data'/'rgb'/filename,here/'data'/'rgb'/filename):
        if not path.is_file():continue
        raw=path.read_bytes()
        if hashlib.sha256(raw).hexdigest()!=RGB_MAP_SHA256:raise ValueError('Unexpected physical map SHA256: '+str(path))
        d=json.loads(raw)
        if len(d['positions'])!=162 or len(d['excluded'])!=2 or {(p['chip'],p['sw'],p['group']) for p in d['positions']}!=FX_PIXEL_SET:raise ValueError('Map geometry mismatch')
        return d
    raise ValueError('Place the tracked '+filename+' next to this app or run from the repo tools directory.')

def main():
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--demo',action='store_true');parser.add_argument('--selftest',action='store_true');args=parser.parse_args()
    if args.selftest:selftest();return
    root=tk.Tk();App(root,args.demo);root.mainloop()

if __name__=='__main__':main()
