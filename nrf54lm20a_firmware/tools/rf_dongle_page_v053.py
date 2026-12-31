"""v0.1.53 RF performance and sensitivity diagnostic; exclusive keyboard control lease."""
import csv
import math
import queue
import struct
import threading
import time
from datetime import datetime
from itertools import product
from uuid import uuid4

KEYBOARD = (0x195d, 0x9000, 0xff60, 0x61)
DONGLE = (0x195d, 0x9001, 0xff61, 0x71)
COUNT = 1000
SITES = ("none","init","idle","encode","write","wait_event","event","flush","deadline","cancel")
STATES = ('Idle', 'Queued', 'Running', 'Done', 'Stopped', 'Error')


class RFSession:
    def __init__(self, identity, hid_module=None):
        self.identity = identity
        self.hid_module = hid_module
        self.dev = None

    def __enter__(self):
        hid = self.hid_module
        if hid is None:
            import hid
        vid, pid, page, usage = self.identity
        entries = [x for x in hid.enumerate(vid, pid)
                   if tuple(x.get(k) for k in ('vendor_id','product_id','usage_page','usage')) == self.identity]
        if len(entries) != 1:
            raise RuntimeError(f'Connect exactly one {vid:04X}:{pid:04X} diagnostic interface; found {len(entries)}')
        self.dev = hid.device()
        try:
            self.dev.open_path(entries[0]['path'])
        except Exception:
            self.dev.close()
            self.dev = None
            raise
        return self

    def __exit__(self, *_):
        if self.dev is not None:
            dev, self.dev = self.dev, None
            dev.close()

    def command(self, op, args=b''):
        if not self.dev or not 0 <= op <= (7 if self.identity==KEYBOARD else 4) or len(args)>27:
            raise ValueError('Invalid or closed RF session')
        tag = b'RPT2' if self.identity == KEYBOARD else b'RFQ2'
        request = b'\0' + tag + bytes([op]) + args + bytes(27-len(args))
        if self.dev.write(request) != len(request):
            raise RuntimeError('RF HID write incomplete')
        # One request/one reply; never retry Start after an uncertain outcome.
        raw = bytes(self.dev.read(33, 850))
        if len(raw)==33 and raw[0]==0:
            raw=raw[1:]
        if len(raw)!=32:
            raise RuntimeError(f'{tag.decode()} op={op}: reply length {len(raw)}, raw={raw.hex()}')
        if raw[:4]==b'RDE2':
            raise RuntimeError(f'Dongle command rejected: rc={struct.unpack_from("<i",raw,4)[0]}')
        return raw

    def status(self, op=0, args=b''):
        raw=self.command(op,args)
        if self.identity==KEYBOARD:
            if raw[:4]!=b'PTS2':
                raise RuntimeError(f'Expected PTS2, got {raw[:4].hex()}; use keyboard FW v0.3.0.51')
            state,flags,ch,phy,sent,ok,fail,attempts,rc,cmd=struct.unpack('<4B4I2i',raw[4:])
            if state>=len(STATES) or flags&~3 or ok+fail>sent or sent>COUNT or phy not in (1,2) or not 2<=ch<=80:
                raise ValueError('Invalid PTS2 statistics')
            if cmd:
                raise RuntimeError(f'Keyboard command rejected: rc={cmd}')
            return dict(state=state,allowed=bool(flags&1),noack=bool(flags&2),
                        ch=ch,phy=phy,sent=sent,ok=ok,fail=fail,attempts=attempts,rc=rc)
        if raw[:4]!=b'RDS2':
            raise RuntimeError(f'Expected RDS2, got {raw[:4].hex()}; use Dongle FW v0.1.6')
        flags,ch,phy,noack,rx,dup,invalid,out_range=struct.unpack_from('<4B4I',raw,4)
        if flags&~3 or noack>1 or (flags&1 and not flags&2) or rx>COUNT:
            raise ValueError('Invalid RDS2 statistics')
        if flags&2 and (not 2<=ch<=80 or phy not in (1,2)):
            raise ValueError('Invalid RDS2 PHY/channel')
        return dict(active=bool(flags&1),configured=bool(flags&2),ch=ch,phy=phy,
                    noack=bool(noack),rx=rx,dup=dup,invalid=invalid,out_range=out_range)

    def bitmap(self):
        data=bytearray()
        expected=b'PBM2' if self.identity==KEYBOARD else b'RBM2'
        for page in range(5):
            raw=self.command(3,bytes([page]))
            if raw[:7]!=expected+bytes([page,5,0]):
                raise RuntimeError('RF bitmap page mismatch')
            data.extend(raw[7:])
        return {i for i in range(COUNT) if data[i//8] & (1<<(i%8))}

    def diagnostics(self):
        raw=self.command(4)
        if raw[:4]!=b'PTD2':
            raise RuntimeError('PTX diagnostics reply mismatch')
        slots,timeouts,power=struct.unpack_from('<IIi',raw,4)
        return dict(slots=slots,timeouts=timeouts,power=power)

    def recovery(self):
        raw=self.command(6)
        if raw[:4]!=b'PBR4':
            raise RuntimeError('PTX busy extension missing; use v0.3.0.51')
        busy,recovered,failed,idle,flush,write,site=struct.unpack_from('<7I',raw,4)
        if busy!=recovered+failed or busy!=idle+flush+write or site>=len(SITES) or write>failed:
            raise RuntimeError('Invalid busy recovery counters')
        return dict(busy=busy,busy_recovered=recovered,busy_failed=failed,
                    busy_idle=idle,busy_flush=flush,busy_write=write,failure_site=SITES[site])

    def reinit(self):
        raw=self.command(7)
        if raw[:4]!=b'PRC5':
            raise RuntimeError('ESB re-init extension missing; use keyboard FW v0.3.0.51')
        attempts,ok,fail,seq,rc,ms,revision=struct.unpack('<4Ii2I',raw[4:])
        if revision!=1 or attempts>2 or attempts!=ok+fail or seq>=COUNT or (not attempts and (seq or rc or ms)):
            raise RuntimeError('Invalid ESB re-init counters')
        return dict(reinit_attempts=attempts,reinit_ok=ok,reinit_failed=fail,
                    reinit_last_seq=seq,reinit_last_rc=rc,reinit_ms=ms)

    def performance(self):
        raw=self.command(5 if self.identity==KEYBOARD else 4)
        if self.identity==KEYBOARD:
            if raw[:4]!=b'PTH3':
                raise RuntimeError('PTX performance extension missing; use v0.3.0.51')
            fields=struct.unpack_from('<10H2I',raw,4)
            if fields[-1]!=1 or sum(fields[:10])>COUNT:
                raise RuntimeError('Invalid PTX performance extension')
            return dict(ok_hist=fields[:5],fail_hist=fields[5:10],tx_ms=fields[10])
        if raw[:4]!=b'RFD3':
            raise RuntimeError('PRX RSSI extension missing; use v0.1.6')
        n,lo,hi,total,squares,elapsed,revision=struct.unpack_from('<I3i3I',raw,4)
        if (revision!=1 or n>COUNT or (not n and any((lo,hi,total,squares))) or
            (n and not (-128<=lo<=hi<=127 and n*lo<=total<=n*hi and
                        total*total<=n*squares<=n*n*16384))):
            raise RuntimeError('Invalid raw RSSI statistics')
        return dict(rssi_n=n,rssi_min=lo,rssi_max=hi,rssi_sum=total,
                    rssi_squares=squares,rx_ms=elapsed)


def validate_performance(tx,rx,diag):
    ok,fail=diag['ok_hist'],diag['fail_hist']
    if sum(ok)!=tx['ok'] or sum(fail)!=tx['fail'] or diag['rssi_n']!=rx['rx']:
        raise RuntimeError('Performance counters and sequence snapshots disagree')
    if not ok[4] and not fail[4]:
        if sum((i+1)*(ok[i]+fail[i]) for i in range(4))!=tx['attempts']:
            raise RuntimeError('Attempt histogram and raw sum disagree')
    return diag


def rssi_summary(n,total,squares):
    if not n:return None,None
    mean=total/n
    return mean,math.sqrt(max(0.0,squares/n-mean*mean))


def settings(ch,phy,noack,power):
    if not 2<=ch<=80 or phy not in (1,2) or noack not in (0,1) or power not in (0,-4,-8):
        raise ValueError('Unsupported RF test settings')
    return struct.pack('<BBBb',ch,phy,noack,power)


def compare(tx,rx,ptx,prx):
    sent=set(range(tx['sent']))
    if len(ptx)!=tx['ok'] or len(prx)!=rx['rx'] or not ptx<=sent or not prx<=sent:
        raise RuntimeError('Inconsistent bitmap/counts; verify single sender and fresh paired test')
    return dict(rx_only=len(prx-ptx),tx_only=len(ptx-prx),neither=len(sent-(ptx|prx)),
                both=len(ptx&prx))


def synchronized_test(stop,on_update,cfg,*,hid_module=None,clock=time.monotonic):
    """Preflight both, start PRX first, then PTX; no parallel HID readers.
    Firmware limits TX to 20 s / 1000 frames, PRX to 30 s, PTX lease to 2.5 s.
    """
    tx=rx=None
    tx_started=rx_started=False
    with RFSession(KEYBOARD,hid_module) as k, RFSession(DONGLE,hid_module) as d:
        try:
            tx,rx=k.status(),d.status()
            on_update(tx,rx,None,None)
            if not tx['allowed'] or tx['state'] in (1,2) or rx['active']:
                raise RuntimeError('USB mode required; stop existing RF test first')
            k.performance();k.recovery();k.reinit();d.performance()  # matching versions required before any radio start
            if stop.is_set():
                return 'Cancelled before Start'
            rx_started=True
            rx=d.status(1,cfg)
            if not rx['active'] or (rx['ch'],rx['phy'],rx['noack'])!=tuple(cfg[:3]):
                raise RuntimeError('PRX did not confirm requested settings')
            if stop.is_set():
                return 'Cancelled before PTX Start'
            tx_started=True
            tx=k.status(1,cfg)
            if tx['state'] not in (1,2) or (tx['ch'],tx['phy'],tx['noack'])!=tuple(cfg[:3]):
                raise RuntimeError('PTX did not confirm requested settings')
            end=clock()+24
            on_update(tx,rx,None,None)
            while tx['state'] in (1,2) and not stop.is_set():
                if clock()>=end:
                    raise RuntimeError('Host test deadline expired')
                if stop.wait(.4):
                    break
                tx=k.status()
                rx=d.status()
                on_update(tx,rx,None,None)
                if not rx['active']:
                    raise RuntimeError('PRX stopped before PTX completed')
            if tx['state'] in (1,2):
                tx=k.status(2)
                until=clock()+2
                while tx['state'] in (1,2) and clock()<until:
                    time.sleep(.1)
                    tx=k.status()
                if tx['state'] in (1,2):
                    raise RuntimeError('PTX stop not confirmed')
            tx_started=False
            # Collect PRX reports after PTX is terminal, then stop receiver.
            time.sleep(.15)
            rx=d.status(2)
            if rx['active']:
                raise RuntimeError('PRX stop not confirmed')
            rx_started=False
            diag=k.diagnostics()
            diag.update(k.performance());diag.update(k.recovery());diag.update(k.reinit());diag.update(d.performance())
            if diag['reinit_ok']>diag['busy_recovered'] or diag['reinit_failed']>diag['busy_failed']:
                raise RuntimeError('ESB re-init and busy counters disagree')
            if diag['power']!=struct.unpack('<b',cfg[3:4])[0]:
                raise RuntimeError('Configured PTX power differs from requested power')
            validate_performance(tx,rx,diag)
            detail=compare(tx,rx,k.bitmap(),d.bitmap())
            on_update(tx,rx,diag,detail)
            if tx['state']==3 and tx['rc']==0 and tx['sent']==COUNT:
                return 'Complete - 1000 submissions'
            return f'{STATES[tx["state"]]} - rc={tx["rc"]}; partial result.'
        finally:
            # A write may have reached the firmware even if the response was lost.
            # Lease/finite receiver window remain independent stop fallbacks.
            if tx_started:
                try: k.status(2)
                except Exception: pass
            if rx_started:
                try: d.status(2)
                except Exception: pass


SWEEPS=('Single setting','Power: -8/-4/0','Channel: 2/40/80','Channel + power: 9 settings')
ADAPTIVE='Adaptive channel (USB bench)'
SURVEY_CHANNELS=(2,10,20,30,40,50,60,70,80)
MAX_RESCAN=3
PACKETS=(1000,10000,50000,100000)
REPEATS=(1,2,3,5,10)


def test_plan(cfg,count,sweep):
    if count not in PACKETS or sweep not in SWEEPS:
        raise ValueError('Invalid RF performance plan')
    ch,phy,noack,power=struct.unpack('<BBBb',cfg)
    channels=(2,40,80) if sweep in (SWEEPS[2],SWEEPS[3]) else (ch,)
    powers=(-8,-4,0) if sweep in (SWEEPS[1],SWEEPS[3]) else (power,)
    return [(settings(c,phy,noack,p),count//COUNT) for c,p in product(channels,powers)]


def result_row(cfg,round_index,target,distance,tx=None,rx=None,diag=None,comparison=None,
               status='error',reason='',host_ms=0):
    ch,phy,noack,power=struct.unpack('<BBBb',cfg)
    row=dict(timestamp=datetime.now().astimezone().isoformat(timespec='seconds'),
             keyboard_fw='0.3.0.51',dongle_fw='0.1.6',app='0.1.52',
             channel=ch,frequency_mhz=2400+ch,phy_mbps=phy,mode='NO_ACK' if noack else 'ACK',
             requested_tx_dbm=power,distance_cm=distance,round=round_index,
             setting_target=target,status=status,reason=reason,host_ms=host_ms)
    # Only coherent terminal snapshots may be used for ratios; error rows retain no unverified counters.
    if tx is None or rx is None or diag is None or comparison is None:return row
    row.update(submitted=tx['sent'],tx_success=tx['ok'],tx_failed=tx['fail'],
               unresolved=tx['sent']-tx['ok']-tx['fail'],attempts_raw_sum=tx['attempts'],
               rx_unique=rx['rx'],rx_duplicate=rx['dup'],rx_invalid=rx['invalid'],
               rx_out_of_range=rx['out_range'],**comparison,
               timeslot_fail_events=diag['slots'],tx_timeouts=diag['timeouts'],
               configured_tx_dbm=diag['power'],tx_elapsed_ms=diag['tx_ms'],rx_elapsed_ms=diag['rx_ms'])
    for key in ('busy','busy_recovered','busy_failed','busy_idle','busy_flush','busy_write','failure_site',
                'reinit_attempts','reinit_ok','reinit_failed','reinit_last_seq','reinit_last_rc','reinit_ms'):
        if key in diag:row[key]=diag[key]
    row['ptx_rc']=tx['rc']
    for kind in ('ok','fail'):
        for i,n in enumerate(diag[kind+'_hist']):
            row[f'{kind}_raw_attempt_{i+1 if i<4 else "other"}']=n
    n=diag['rssi_n']
    row.update(rssi_raw_n=n,rssi_raw_sum=diag['rssi_sum'],rssi_raw_squares=diag['rssi_squares'])
    if n:
        mean,std=rssi_summary(n,diag['rssi_sum'],diag['rssi_squares'])
        row.update(rssi_raw_min=diag['rssi_min'],rssi_raw_max=diag['rssi_max'],
                   rssi_raw_mean=mean,rssi_raw_stddev=std)
    if tx['sent']:
        row.update(delivery_pct=100*rx['rx']/tx['sent'],missing_pct=100*(tx['sent']-rx['rx'])/tx['sent'])
        if not noack:
            row.update(ack_pct=100*tx['ok']/tx['sent'],ack_failure_pct=100*tx['fail']/tx['sent'])
            # Raw attempt count 1 is the first-attempt candidate, not a calibrated/independent RF measurement.
            if not diag['ok_hist'][4] and not diag['fail_hist'][4]:
                row.update(ack_raw1_pct=100*diag['ok_hist'][0]/tx['sent'],
                           extra_attempts_raw=tx['attempts']-tx['ok']-tx['fail'])
    return row


def aggregate(rows):
    """Pool only coherent complete rounds of one setting; weighted RSSI, no averaging percentages."""
    rows=[r for r in rows if r['status']=='complete']
    sent=sum(r['submitted'] for r in rows)
    rx=sum(r['rx_unique'] for r in rows)
    ok=sum(r['tx_success'] for r in rows)
    n=sum(r['rssi_raw_n'] for r in rows)
    mean,std=rssi_summary(n,sum(r['rssi_raw_sum'] for r in rows),sum(r['rssi_raw_squares'] for r in rows))
    return dict(rounds=len(rows),sent=sent,rx=rx,ok=ok,n=n,mean=mean,std=std,
                fail=sum(r['tx_failed'] for r in rows),
                extra=sum(r.get('extra_attempts_raw',0) for r in rows),
                busy=sum(r.get('busy',0) for r in rows),
                recovered=sum(r.get('busy_recovered',0) for r in rows))


def setting_results(rows):
    grouped={}
    for row in rows:
        key=(row['channel'],row['requested_tx_dbm'],row['phy_mbps'],row['mode'])
        grouped.setdefault(key,[]).append(row)
    out=[]
    for (ch,power,phy,mode),group in grouped.items():
        a=aggregate(group);sent=a['sent']
        a.update(label=f'{ch}/{power:+d}',partial=len(group)-a['rounds'],
                 busy_all=sum(r.get('busy',0) for r in group),
                 recovered_all=sum(r.get('busy_recovered',0) for r in group),
                 busy_failed_all=sum(r.get('busy_failed',0) for r in group),
                 rx_pct=100*a['rx']/sent if sent else None,
                 ack_pct=100*a['ok']/sent if sent and mode=='ACK' else None,
                 fail_pct=100*a['fail']/sent if sent and mode=='ACK' else None,
                 extra_rate=100*a['extra']/sent if sent and mode=='ACK' and
                    all('extra_attempts_raw' in r for r in group if r['status']=='complete') else None)
        out.append(a)
    return out


def run_series(stop,on_update,on_progress,on_record,cfg,count,sweep,distance,*,repeat=1,runner=synchronized_test):
    if repeat not in REPEATS:raise ValueError("Invalid repeat count")
    plan=test_plan(cfg,count,sweep)
    total=sum(rounds for _,rounds in plan)*repeat
    done=0
    series_id=uuid4().hex
    def record(row,totals):
        row['series_id']=series_id;row['repeat_cycle']=cycle;row['repeat_target']=repeat;on_record(row,totals)
    grouped={}
    for setting_index,(cfg,rounds) in enumerate(plan*repeat):
        cycle=setting_index//len(plan)+1
        rows=grouped.setdefault(cfg,[])
        ch,phy,noack,power=struct.unpack('<BBBb',cfg)
        for i in range(1,rounds+1):
            if stop.is_set():return f'Stopped after {done}/{total} complete rounds.'
            on_progress(f'Cycle {cycle}/{repeat} | Round {done+1}/{total} | CH {ch} / {phy} Mbps / requested {power} dBm | {i}/{rounds}')
            final=None
            started=time.monotonic()
            def update(t,r,d,c):
                nonlocal final
                if d is not None and c is not None:final=(t,r,d,c)
                on_update(t,r,d,c)
            try:
                result=runner(stop,update,cfg)
                elapsed=int((time.monotonic()-started)*1000)
                if final is None:
                    record(result_row(cfg,i,count,distance,status='cancelled' if stop.is_set() else 'error',
                                         reason=result,host_ms=elapsed),aggregate(rows))
                    return result
                tx,rx,diag,comparison=final
                complete=(tx['state']==3 and tx['rc']==0 and tx['sent']==COUNT and
                          tx['ok']+tx['fail']==COUNT and not diag['slots'] and not diag['timeouts'] and not diag.get('busy_failed',0))
                row=result_row(cfg,i,count,distance,*final,status='complete' if complete else 'partial',
                               reason=result,host_ms=elapsed)
                rows.append(row);record(row,aggregate(rows))
                if not complete:return f'Incomplete round {done+1}/{total}: {result}; series stopped.'
                done+=1
            except Exception as ex:
                record(result_row(cfg,i,count,distance,status='error',reason=str(ex),
                                     host_ms=int((time.monotonic()-started)*1000)),aggregate(rows))
                raise
    return f'Complete: {done}/{total} rounds, {done*COUNT:,} submissions. Export CSV for comparison.'


def quality(row):
    """Measured link quality, not a passive energy/Wi-Fi scan."""
    if row.get('status')!='complete' or row.get('mode')!='ACK' or row.get('submitted')!=COUNT:
        return 'Unknown'
    values=(row.get('delivery_pct'),row.get('ack_pct'),row.get('ack_raw1_pct'))
    if any(v is None for v in values):return 'Unknown'
    if any(row.get(k,0) for k in ('busy','reinit_attempts','rx_duplicate','rx_invalid','rx_out_of_range')):return 'Degraded'
    return 'Clean candidate' if all(v>=limit for v,limit in zip(values,(99.9,99.5,95.0))) else 'Degraded'


def channel_choice(current,measurements):
    """Two recent clean windows, improvement margin; never switch on unknown data."""
    source=measurements.get(current,())
    if len(source)!=2 or any(quality(r)=='Unknown' for r in source):return current
    if not all(quality(r)=='Degraded' for r in source):return current
    def metrics(rs):
        return tuple(min(r[k] for r in rs) for k in ('delivery_pct','ack_pct','ack_raw1_pct'))
    baseline=metrics(source)
    choices=[]
    for ch,rs in measurements.items():
        if ch==current or len(rs)!=2 or not all(quality(r)=='Clean candidate' for r in rs):continue
        vals=metrics(rs)
        if any(v<b for v,b in zip(vals,baseline)):continue
        if not any(v-b>=m-1e-9 for v,b,m in zip(vals,baseline,(0.1,0.5,5.0))):continue
        choices.append((vals,-ch,ch))
    return max(choices)[2] if choices else current


def run_adaptive(stop,on_update,on_progress,on_record,cfg,count,distance,*,runner=synchronized_test):
    """USB-coordinated probe rounds. No in-flight hop, HID forwarding, or Wi-Fi detection."""
    current,phy,noack,power=struct.unpack('<BBBb',cfg)
    if noack or count not in PACKETS:raise ValueError('Adaptive requires ACK and a supported frame target')
    series_id=uuid4().hex;survey_id=0;monitor=[];bad=0;switches=0;rescans=0
    pending_switch=None;channels=tuple(sorted(set(SURVEY_CHANNELS+(current,))))
    def one(ch,phase,index):
        final=None;start=time.monotonic();setting=settings(ch,phy,0,power)
        def update(t,r,d,c):
            nonlocal final
            if d is not None and c is not None:final=(t,r,d,c)
            on_update(t,r,d,c)
        if stop.is_set():return None
        on_progress(f'{phase} | CH {ch} | active CH {current} | {index}')
        try:reason=runner(stop,update,setting)
        except Exception as ex:
            row=result_row(setting,index,count,distance,status='error',reason=str(ex),host_ms=int((time.monotonic()-start)*1000))
            row.update(series_id=series_id,repeat_cycle=1,repeat_target=1,phase=phase,survey_id=survey_id,active_channel=current,channel_quality='Unknown')
            on_record(row,aggregate(monitor));raise
        complete=bool(final and final[0]['state']==3 and final[0]['rc']==0 and final[0]['sent']==COUNT and
                      final[0]['ok']+final[0]['fail']==COUNT and not final[2]['slots'] and not final[2]['timeouts'] and not final[2].get('busy_failed',0))
        row=result_row(setting,index,count,distance,*(final or ()),status='complete' if complete else 'partial' if final else 'error',reason=reason,host_ms=int((time.monotonic()-start)*1000))
        row.update(series_id=series_id,repeat_cycle=1,repeat_target=1,phase=phase,survey_id=survey_id,
                   active_channel=current,channel_quality=quality(row))
        return row
    def survey():
        nonlocal survey_id
        survey_id+=1;measured={}
        # Probe current last to minimize age of its comparison; each runner
        # confirms terminal PTX + PRX before the next channel is configured.
        for ch in [c for c in channels if c!=current]+[current]:
            rs=measured[ch]=[]
            for i in (1,2):
                row=one(ch,'survey',i)
                if row is None:return None
                rs.append(row)
                row['channel_mark']='Provisional' if i==1 else ('Clean candidate' if all(quality(r)=='Clean candidate' for r in rs) else 'Unknown' if any(quality(r)=='Unknown' for r in rs) else 'Degraded')
                on_record(row,aggregate(monitor))
                if row['status']!='complete' or stop.is_set():return None
        return measured
    measured=survey()
    if measured is None:return 'Adaptive stopped during initial survey; no automatic retry.'
    candidate=channel_choice(current,measured)
    if candidate!=current:pending_switch=(current,candidate);current=candidate;switches+=1
    for i in range(1,count//COUNT+1):
        row=one(current,'monitor',i)
        if row is None:return f'Adaptive stopped: {len(monitor)*COUNT:,} complete monitor submissions.'
        if pending_switch:
            row['switch_from'],row['switch_to']=pending_switch
            row['switch_confirmed']=int(row.get('submitted',0)>0)
            pending_switch=None
        if row['status']=='complete':monitor.append(row)
        on_record(row,aggregate(monitor))
        if row['status']!='complete':return f'Adaptive incomplete on CH {current}; series stopped.'
        bad=bad+1 if quality(row)=='Degraded' else 0
        if bad>=2 and i<count//COUNT and rescans<MAX_RESCAN:
            rescans+=1;measured=survey();bad=0
            if measured is None:return 'Adaptive stopped during re-survey.'
            candidate=channel_choice(current,measured)
            if candidate!=current:pending_switch=(current,candidate);current=candidate;switches+=1
    return f'Adaptive complete: {count:,} monitor submissions | active CH {current} | {switches} coordinated switches. Survey frames separate.'


def export_csv(path,rows):
    if not rows:raise ValueError('No RF results to export')
    fields=list(dict.fromkeys(k for row in rows for k in row))
    with open(path,'w',encoding='utf-8-sig',newline='') as file:
        writer=csv.DictWriter(file,fieldnames=fields);writer.writeheader();writer.writerows(rows)


class RFDonglePage:
    def __init__(self,parent,root,demo=False,prepare=None,released=None):
        import tkinter as tk
        from tkinter import ttk
        self.parent,self.demo=parent,demo
        self.prepare,self.released=prepare,released
        self.results=queue.Queue()
        self.records=[]
        self.running=self.closed=False
        self.stop_event=threading.Event()
        panel=tk.Frame(parent,bg='#101c2a');panel.pack(fill='both',expand=True)
        def label(var=None,text=None,fg='white',size=12):
            widget=tk.Label(panel,textvariable=var,text=text,bg='#101c2a',fg=fg,font=('Segoe UI',size),justify='left',wraplength=1020)
            widget.pack(anchor='w',padx=22,pady=5)
        label(text='RF Performance & Sensitivity Diagnostic',size=21)
        label(text='Keyboard v0.3.0.51 / Dongle v0.1.6 / v0.1.7 DFU | ESB engineering | USB',fg='#abc6d7')
        bar=tk.Frame(panel,bg='#101c2a');bar.pack(anchor='w',padx=22,pady=8)
        self.channel=tk.StringVar(value='40');self.phy=tk.StringVar(value='2')
        self.mode=tk.StringVar(value='ACK');self.power=tk.StringVar(value='0')
        self.settings=[]
        for name,var,choices,width in [('Channel',self.channel,tuple(str(i) for i in range(2,81)),5),
                                      ('PHY Mbps',self.phy,('1','2'),5),
                                      ('Mode',self.mode,('ACK','No ACK'),9),
                                      ('Requested TX dBm',self.power,('0','-4','-8'),5)]:
            tk.Label(bar,text=name,bg='#101c2a',fg='white').pack(side='left',padx=(0,4))
            box=ttk.Combobox(bar,textvariable=var,values=choices,width=width,state='readonly')
            box.pack(side='left',padx=(0,14));self.settings.append(box)
        planbar=tk.Frame(panel,bg='#101c2a');planbar.pack(anchor='w',padx=22,pady=4)
        self.count=tk.StringVar(value='1000');self.sweep=tk.StringVar(value=SWEEPS[0]);self.repeat=tk.StringVar(value='1')
        self.distance=tk.StringVar(value='')
        for name,var,choices,width in [('Frames / setting',self.count,tuple(str(n) for n in PACKETS),9),
                                      ('Sweep',self.sweep,SWEEPS+(ADAPTIVE,),30)]:
            tk.Label(planbar,text=name,bg='#101c2a',fg='white').pack(side='left',padx=(0,4))
            box=ttk.Combobox(planbar,textvariable=var,values=choices,width=width,state='readonly')
            box.pack(side='left',padx=(0,12));self.settings.append(box)
        tk.Label(planbar,text='Distance cm (optional)',bg='#101c2a',fg='white').pack(side='left')
        self.distance_entry=ttk.Entry(planbar,textvariable=self.distance,width=8)
        self.distance_entry.pack(side='left',padx=4)
        repeatbar=tk.Frame(panel,bg='#101c2a');repeatbar.pack(anchor='w',padx=22,pady=2)
        tk.Label(repeatbar,text='Repeat full sweep',bg='#101c2a',fg='white').pack(side='left',padx=(0,6))
        repeatbox=ttk.Combobox(repeatbar,textvariable=self.repeat,values=tuple(map(str,REPEATS)),width=5,state='readonly')
        repeatbox.pack(side='left');self.settings.append(repeatbox)
        controls=tk.Frame(panel,bg='#101c2a');controls.pack(anchor='w',padx=22,pady=10)
        self.start_btn=ttk.Button(controls,text='Start RF test',command=lambda:self.request('start'),style='Accent.TButton')
        self.stop_btn=ttk.Button(controls,text='Stop TX + RX',command=lambda:self.request('stop'))
        self.refresh_btn=ttk.Button(controls,text='Refresh',command=lambda:self.request('refresh'))
        self.rx_btn=ttk.Button(controls,text='Start RX only',command=lambda:self.request('rx'))
        self.export_btn=ttk.Button(controls,text='Export CSV',command=self.save_csv,state='disabled')
        self.results_btn=ttk.Button(controls,text='Sweep results',command=self.show_results,state='disabled')
        self.map_btn=ttk.Button(controls,text='Channel map',command=self.show_channel_map,state='disabled')
        for b in (self.start_btn,self.stop_btn,self.refresh_btn,self.rx_btn,self.export_btn,self.results_btn,self.map_btn):b.pack(side='left',padx=(0,8))
        dfubar=tk.Frame(panel,bg='#101c2a');dfubar.pack(anchor='w',padx=22,pady=4)
        self.dfu_buttons=[]
        for label_text,action in [('Dongle DFU status','info'),('Update Dongle firmware','update'),('Confirm trial','confirm'),('Reboot / revert','reboot')]:
            b=ttk.Button(dfubar,text=label_text,command=lambda a=action:self.dfu_request(a))
            b.pack(side='left',padx=(0,8));self.dfu_buttons.append(b)
        self.status=tk.StringVar(value='Connect both PCBA by USB.')
        self.tx=tk.StringVar(value='Keyboard PTX: --')
        self.rx=tk.StringVar(value='Dongle PRX: --')
        self.stats=tk.StringVar(value='Sequence comparison: --')
        self.summary=tk.StringVar(value='Setting totals: --')
        label(var=self.status,fg='#80ddc5',size=16)
        label(var=self.tx);label(var=self.rx);label(var=self.stats,fg='#abc6d7')
        label(var=self.summary,fg='#80ddc5')
        label(text='RSSI raw (uncalibrated); ACK raw=1 is first-attempt candidate. No ACK mode = local TX success only. No calibrated sensitivity or measured TX power.',fg='#abc6d7')
        parent.bind('<Destroy>',self._destroy,add='+');parent.after(100,self.poll)

    def _destroy(self,event):
        if event.widget is self.parent:
            self.closed=True;self.cancel()

    def cancel(self):self.stop_event.set()

    def buttons(self):
        for b in (self.start_btn,self.refresh_btn,self.rx_btn,*self.dfu_buttons):
            b.configure(state='disabled' if self.running else 'normal')
        self.stop_btn.configure(state='disabled' if self.stop_event.is_set() and self.running else 'normal')
        for box in self.settings:box.configure(state='disabled' if self.running else 'readonly')
        self.distance_entry.configure(state='disabled' if self.running else 'normal')
        self.export_btn.configure(state='normal' if self.records and not self.running else 'disabled')
        self.results_btn.configure(state='normal' if self.records and not self.running else 'disabled')
        self.map_btn.configure(state='normal' if any(r.get('phase')=='survey' for r in self.records) and not self.running else 'disabled')

    def dfu_request(self,action):
        from tkinter import filedialog,messagebox
        from dongle_dfu import DongleDFU,parse_package,version_text
        if self.demo or self.running:return
        path=None
        if action=='update':
            path=filedialog.askopenfilename(filetypes=[('Signed Dongle DFU','*.ddfu')])
            if not path:return
            try:_,_,v=parse_package(path)
            except Exception as ex:self.status.set(str(ex));return
            if not messagebox.askyesno('Dongle USB DFU',f'Install signed Dongle v{version_text(v)}? Keep USB connected. Trial stays unconfirmed until you verify RF and click Confirm trial.'):
                return
        if action=='confirm' and not messagebox.askyesno('Confirm trial','Confirm only after USB PnP and RF tests pass. This removes automatic rollback of this trial. Continue?'):return
        if action=='reboot' and not messagebox.askyesno('Reboot Dongle','Reboot the pending update or revert an unconfirmed trial?'):return
        self.running=True;self.stop_event.clear();self.buttons()
        self.status.set('Opening exclusive Dongle HID...')
        def worker():
            try:
                with RFSession(DONGLE) as session:
                    r=session.status()
                    if r['active']:raise RuntimeError('Stop RF RX before DFU')
                    dfu=DongleDFU(session.dev)
                    if action=='update':
                        target=dfu.stage(path,lambda x:self.results.put(('progress',x)),self.stop_event)
                    elif action=='confirm':
                        info=dfu.command(0)
                        if info['confirmed']:raise RuntimeError('No unconfirmed trial')
                        info=dfu.command(8,struct.pack('<I',info['version']))
                        if not info['confirmed']:raise RuntimeError('Confirmation not verified')
                    elif action=='reboot':dfu.command(7)
                    else:info=dfu.command(0)
                if action=='update':
                    # Wait for the old HID handle to close and query the new application.
                    self.results.put(('progress','Waiting for Dongle USB re-enumeration...'))
                    until=time.monotonic()+120
                    time.sleep(2)
                    while True:
                        try:
                            with RFSession(DONGLE) as session:
                                info=DongleDFU(session.dev).command(0)
                            if info['version']==target and not info['confirmed']:break
                        except Exception:pass
                        if time.monotonic()>=until:raise RuntimeError('Trial version not verified. Check Dongle status or reconnect for rollback.')
                        time.sleep(1)
                    result=f'Dongle v{version_text(target)} trial running. Verify RF, then Confirm trial, or Reboot / revert.'
                elif action=='reboot':result='Reboot requested. Check Dongle DFU status after USB reconnect.'
                else:result=f'Dongle v{version_text(info["version"])} | confirmed={info["confirmed"]} | swap={info["swap"]} | state={info["state"]}'
                self.results.put(('done',result))
            except Exception as ex:self.results.put(('error',str(ex)))
        threading.Thread(target=worker,daemon=True).start()

    def request(self,action):
        if self.demo:
            self.status.set('Demo: no hardware requests.');return
        if self.running:
            if action=='stop':self.cancel();self.status.set('Stopping...');self.buttons()
            return
        self.running=True;self.stop_event.clear();self.buttons()
        try:
            cfg=settings(int(self.channel.get()),int(self.phy.get()),int(self.mode.get()=='No ACK'),int(self.power.get()))
            count=int(self.count.get());sweep=self.sweep.get();distance=self.distance.get().strip();repeat=int(self.repeat.get())
            if distance and (not math.isfinite(float(distance)) or float(distance)<0):
                raise ValueError('Distance must be a non-negative number in cm')
            adaptive=sweep==ADAPTIVE and action=='start'
            if adaptive and (cfg[2] or repeat!=1):raise ValueError('Adaptive requires ACK mode and Repeat=1')
            plan=test_plan(cfg,count,SWEEPS[0] if sweep==ADAPTIVE else sweep)
            if adaptive:
                from tkinter import messagebox
                probes=2*len(set(SURVEY_CHANNELS+(cfg[0],)))
                if not messagebox.askyesno('Adaptive RF bench',f'{probes} survey rounds plus {count//COUNT} monitor rounds; up to {MAX_RESCAN} re-surveys. Both PCBA must stay USB connected. Start?'):
                    self.running=False;self.buttons();return
            if action=='start' and not adaptive and sum(n for _,n in plan)*repeat>1:
                from tkinter import messagebox
                rounds=sum(n for _,n in plan)*repeat
                if not messagebox.askyesno('RF series',f'{rounds} rounds, {rounds*COUNT:,} frames. Allow approximately {rounds*15/60:.1f} minutes. Start?'):
                    self.running=False;self.buttons();return
            lease=self.prepare() if self.prepare and action!='rx' else None
        except Exception as ex:
            self.running=False;self.buttons();self.status.set(str(ex))
            if self.released:self.released()
            return
        self.status.set('Preparing exclusive device access...')
        self.summary.set('Setting totals: --')
        self.tx.set('Keyboard PTX: --');self.rx.set('Dongle PRX: --');self.stats.set('Sequence comparison: --')
        def update(t,r,diag=None,comparison=None):
            self.results.put(('update',(t,r,diag,comparison,action=='start')))
        def worker():
            try:
                if lease:
                    ready,errors,abandoned=lease
                    if not ready.wait(10):
                        abandoned.set();raise RuntimeError('Keyboard handoff timeout')
                    if errors:raise RuntimeError(errors[0])
                if self.stop_event.is_set() and action!='stop':raise RuntimeError('Cancelled')
                if action=='start':
                    progress=lambda msg:self.results.put(('progress',msg))
                    record=lambda row,agg:self.results.put(('record',(row,agg)))
                    if adaptive:result=run_adaptive(self.stop_event,update,progress,record,cfg,count,distance)
                    else:result=run_series(self.stop_event,update,progress,record,cfg,count,sweep,distance,repeat=repeat)
                elif action=='rx':
                    with RFSession(DONGLE) as d:
                        r=d.status();d.performance()
                        if r['active']:raise RuntimeError('Stop existing PRX first')
                        attempted=False
                        try:
                            attempted=True;r=d.status(1,cfg);update(None,r)
                            if not r['active'] or (r['ch'],r['phy'],r['noack'])!=tuple(cfg[:3]):
                                raise RuntimeError('PRX settings not confirmed')
                            until=time.monotonic()+30
                            while r['active'] and not self.stop_event.wait(.4) and time.monotonic()<until:
                                r=d.status();update(None,r)
                            if r['active']:r=d.status(2);update(None,r)
                            if r['active']:raise RuntimeError('PRX stop not confirmed')
                            attempted=False
                            update(None,r,d.performance())
                        finally:
                            if attempted:
                                try:d.status(2)
                                except Exception:pass
                    result='RX-only test ended.'
                else:
                    issues=[]
                    for identity in (KEYBOARD,DONGLE):
                        try:
                            with RFSession(identity) as session:
                                state=session.status(2 if action=='stop' else 0)
                                update(state if identity==KEYBOARD else None,state if identity==DONGLE else None)
                        except Exception as ex:issues.append(str(ex))
                    if issues:raise RuntimeError(' | '.join(issues))
                    result='Status read.' if action=='refresh' else 'Stop requested; Refresh to confirm terminal state.'
                self.results.put(('done',result))
            except Exception as ex:self.results.put(('error',str(ex)))
        threading.Thread(target=worker,daemon=True).start()

    def render(self,t,r,diag,comparison,paired):
        if t:
            label='TX success (no ACK)' if t['noack'] else 'ACK'
            self.tx.set(f'Keyboard PTX: {STATES[t["state"]]}  CH {t["ch"]} / {t["phy"]} Mbps  |  Submitted {t["sent"]}  |  {label} {t["ok"]}  |  Failed {t["fail"]}\nRaw attempt sum {t["attempts"]}  |  rc={t["rc"]}')
        if r:
            self.rx.set(f'Dongle PRX: {"Active" if r["active"] else "Inactive"}  |  Unique RX {r["rx"]}  |  Duplicate {r["dup"]}  |  Invalid {r["invalid"]}  |  Out of range {r["out_range"]}')
        if not paired and r and diag and 'rssi_n' in diag:
            self.stats.set(self.rssi_text(diag))
        if paired and t and r:
            if comparison is None:
                self.stats.set('Collecting RF frames; final delivery rates require matching terminal snapshots.')
                return
            msg=f'RX / submitted: {r["rx"]/t["sent"]:.1%} | Missing: {(t["sent"]-r["rx"])/t["sent"]:.1%}' if t['sent'] else 'No submitted frames'
            if t['sent'] and not t['noack']:msg+=f'  |  ACK / submitted: {t["ok"]/t["sent"]:.1%}'
            if comparison:
                msg+=f'\nRX only {comparison["rx_only"]}  |  {"TX-completed" if t["noack"] else "ACK"} only {comparison["tx_only"]}  |  Both {comparison["both"]}  |  Neither {comparison["neither"]}'
            if diag:
                msg+=f'\nTimeslot errors {diag["slots"]} | TX timeouts {diag["timeouts"]} | Configured TX {diag["power"]} dBm (not measured)'
                msg+=f'\nRaw attempts bins 1/2/3/4/other: success {list(diag["ok_hist"])}; fail {list(diag["fail_hist"])}'
                if t['sent'] and not t['noack'] and not diag['ok_hist'][4] and not diag['fail_hist'][4]:
                    msg+=f'\nACK raw=1: {diag["ok_hist"][0]/t["sent"]:.1%} | Extra raw attempts: {t["attempts"]-t["ok"]-t["fail"]}'
                if t['sent'] and not t['noack']:msg+=f' | ACK failures/submitted: {t["fail"]/t["sent"]:.1%}'
                msg+=f'\n{self.rssi_text(diag)} | TX {diag["tx_ms"]/1000:.2f}s'
                msg+=f'\nBusy {diag["busy"]} | recovered {diag["busy_recovered"]} | failed {diag["busy_failed"]} | idle/flush/write {diag["busy_idle"]}/{diag["busy_flush"]}/{diag["busy_write"]} | error site {diag["failure_site"]}'
                if 'reinit_attempts' in diag:msg+=f'\nESB re-init {diag["reinit_attempts"]} | ok {diag["reinit_ok"]} | failed {diag["reinit_failed"]} | next seq {diag["reinit_last_seq"]} | rc {diag["reinit_last_rc"]}'
            self.stats.set(msg)

    @staticmethod
    def rssi_text(diag):
        n=diag['rssi_n']
        if not n:return 'RSSI raw: no accepted-frame samples'
        mean,std=rssi_summary(n,diag['rssi_sum'],diag['rssi_squares'])
        return f'RSSI raw n={n} | min {diag["rssi_min"]} max {diag["rssi_max"]} mean {mean:.2f} SD {std:.2f}'

    def show_results(self):
        import tkinter as tk
        from tkinter import ttk
        if not self.records:return
        latest=self.records[-1]['series_id']
        rows=[r for r in self.records if r['series_id']==latest and r.get('phase')!='survey']
        if not rows:return self.show_channel_map()
        data=setting_results(rows)
        win=tk.Toplevel(self.parent);win.title('RF sweep results - last series')
        win.geometry('1120x650')
        columns=('setting','done','partial','sent','rx','ack','failure','retry','rssi','busy','recovered','busyfail')
        table=ttk.Treeview(win,columns=columns,show='headings',height=min(9,len(data)))
        heads=('CH / dBm','Complete','Other','Submitted','RX %','ACK %','ACK fail %','Extra raw','RSSI raw','Busy','Recovered','Busy fail')
        for col,label in zip(columns,heads):
            table.heading(col,text=label);table.column(col,width=110 if col=='setting' else 86,anchor='center')
        table.pack(fill='x',padx=10,pady=8)
        for a in data:
            def fmt(value):return '--' if value is None else f'{value:.2f}'
            table.insert('','end',values=(a['label'],a['rounds'],a['partial'],a['sent'],fmt(a['rx_pct']),fmt(a['ack_pct']),fmt(a['fail_pct']),a['extra'] if a['extra_rate'] is not None else '--',fmt(a['mean']),a['busy_all'],a['recovered_all'],a['busy_failed_all']))
        tk.Label(win,text='Complete rounds only for RF metrics. Busy counts include coherent partial rows. RSSI raw is uncalibrated.').pack(anchor='w',padx=10)
        canvas=tk.Canvas(win,bg='white',height=360);canvas.pack(fill='both',expand=True,padx=10,pady=8)
        def redraw(event=None):
            canvas.delete('all');w=max(canvas.winfo_width(),300);h=max(canvas.winfo_height(),240)
            for j,(key,title) in enumerate((('fail_pct','ACK fail %'),('mean','RSSI raw mean'),('extra_rate','Extra raw attempts / 100 frames'))):
                top=j*h/3;bottom=(j+1)*h/3-25;left=150;right=w-20
                canvas.create_text(8,top+18,text=title,anchor='w',fill='#16364c')
                vals=[a[key] for a in data];valid=[v for v in vals if v is not None]
                if not valid:continue
                lo=min(0,min(valid));hi=max(valid);hi=max(lo+1,hi)
                last=None
                for i,(a,v) in enumerate(zip(data,vals)):
                    if v is None:last=None;continue
                    x=left+(right-left)*(i+.5)/len(data);y=bottom-(bottom-top-24)*(v-lo)/(hi-lo)
                    if last:canvas.create_line(*last,x,y,fill='#229c87',width=2)
                    canvas.create_oval(x-3,y-3,x+3,y+3,fill='#229c87',outline='')
                    canvas.create_text(x,y-9,text=f'{v:.2f}',font=('Segoe UI',8),fill='#16364c')
                    canvas.create_text(x,bottom+10,text=a['label'],font=('Segoe UI',8))
                    last=(x,y)
        canvas.bind('<Configure>',redraw)

    def show_channel_map(self):
        import tkinter as tk
        from tkinter import ttk
        samples=[r for r in self.records if r.get('phase')=='survey']
        if not samples:return
        last=samples[-1];rows=[r for r in samples if r['series_id']==last['series_id'] and r['survey_id']==last['survey_id']]
        win=tk.Toplevel(self.parent);win.title('RF channel quality - latest survey (link probes)')
        cols=('ch','freq','mark','rx','ack','first','busy')
        table=ttk.Treeview(win,columns=cols,show='headings',height=10)
        for c,h in zip(cols,('Channel','MHz','Quality mark','Worst RX %','Worst ACK %','Worst first %','Busy')):
            table.heading(c,text=h);table.column(c,width=140 if c=='mark' else 100,anchor='center')
        table.tag_configure('Clean candidate',background='#d9f5e6');table.tag_configure('Degraded',background='#ffebd0')
        surveyed=set(SURVEY_CHANNELS+(last['active_channel'],))
        for ch in sorted(surveyed|{r['channel'] for r in rows}):
            rs=[r for r in rows if r['channel']==ch];mark=rs[-1].get('channel_mark','Unknown') if rs else 'Unknown'
            def worst(k):
                return f'{min(r[k] for r in rs):.2f}' if len(rs)==2 and all(k in r for r in rs) else '--'
            table.insert('','end',values=(ch,2400+ch,mark,worst('delivery_pct'),worst('ack_pct'),worst('ack_raw1_pct'),sum(r.get('busy',0) for r in rs)),tags=(mark,))
        table.pack(fill='both',expand=True,padx=10,pady=10)
        monitor=[r for r in self.records if r['series_id']==last['series_id'] and r.get('phase')=='monitor']
        active=monitor[-1]['channel'] if monitor else last['active_channel']
        tk.Label(win,text=f'Last monitor channel: {active} | green = two clean link-probe windows, NOT Wi-Fi-free. No passive energy scan.').pack(anchor='w',padx=10,pady=5)

    def save_csv(self):
        from tkinter import filedialog,messagebox
        name=filedialog.asksaveasfilename(defaultextension='.csv',filetypes=[('CSV','*.csv')],
                                         initialfile=datetime.now().strftime('RF_Performance_%Y%m%d_%H%M%S.csv'))
        if name:
            try:
                export_csv(name,self.records);self.status.set(f'Saved {len(self.records)} round records: {name}')
            except Exception as ex:messagebox.showerror('CSV export',str(ex))

    def poll(self):
        if self.closed:return
        try:
            while True:
                kind,data=self.results.get_nowait()
                if kind=='update':self.render(*data)
                elif kind=='progress':self.status.set(data)
                elif kind=='record':
                    row,agg=data;self.records.append(row)
                    if row.get('phase')=='survey':
                        self.summary.set(f'Survey {row["survey_id"]} | CH {row["channel"]}: {row.get("channel_mark","Unknown")} | monitor TX {agg["sent"]:,}')
                        continue
                    if agg['sent']:
                        mode='ACK' if row['mode']=='ACK' else 'TX local'
                        prefix='Adaptive monitor totals across channels' if row.get('phase')=='monitor' else 'Setting totals'
                        m=f'{prefix}: {agg["rounds"]} complete rounds | TX {agg["sent"]:,} | RX {agg["rx"]:,} ({agg["rx"]/agg["sent"]:.2%}) | {mode} {agg["ok"]:,} ({agg["ok"]/agg["sent"]:.2%})'
                        if agg['n']:m+=f' | RSSI raw pooled {agg["mean"]:.2f} +/- {agg["std"]:.2f}'
                        self.summary.set(m)
                    else:self.summary.set('Setting totals: no complete rounds')
                else:
                    self.running=False;self.buttons()
                    if self.released:self.released()
                    self.status.set(data if kind=='done' else 'Error: '+data+' | Refresh before retrying.')
        except queue.Empty:pass
        self.parent.after(100,self.poll)
