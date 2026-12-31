"""v0.1.49 synchronized engineering RF test; exclusive keyboard control lease."""
import queue
import struct
import threading
import time

KEYBOARD = (0x195d, 0x9000, 0xff60, 0x61)
DONGLE = (0x195d, 0x9001, 0xff61, 0x71)
COUNT = 1000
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
        if not self.dev or not 0 <= op <= 4 or len(args)>27:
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
                raise RuntimeError(f'Expected PTS2, got {raw[:4].hex()}; use keyboard FW v0.3.0.48')
            state,flags,ch,phy,sent,ok,fail,attempts,rc,cmd=struct.unpack('<4B4I2i',raw[4:])
            if state>=len(STATES) or flags&~3 or ok+fail>sent or sent>COUNT or phy not in (1,2) or not 2<=ch<=80:
                raise ValueError('Invalid PTS2 statistics')
            if cmd:
                raise RuntimeError(f'Keyboard command rejected: rc={cmd}')
            return dict(state=state,allowed=bool(flags&1),noack=bool(flags&2),
                        ch=ch,phy=phy,sent=sent,ok=ok,fail=fail,attempts=attempts,rc=rc)
        if raw[:4]!=b'RDS2':
            raise RuntimeError(f'Expected RDS2, got {raw[:4].hex()}; use Dongle FW v0.1.5')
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
                if not rx['active'] and tx['state'] in (1,2):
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
            detail=compare(tx,rx,k.bitmap(),d.bitmap())
            on_update(tx,rx,diag,detail)
            if tx['state']==3 and tx['rc']==0 and tx['sent']==COUNT:
                return 'Complete �X 1000 submissions; compare actual RX and ACK.'
            return f'{STATES[tx["state"]]} �X rc={tx["rc"]}; partial result.'
        finally:
            # A write may have reached the firmware even if the response was lost.
            # Lease/finite receiver window remain independent stop fallbacks.
            if tx_started:
                try: k.status(2)
                except Exception: pass
            if rx_started:
                try: d.status(2)
                except Exception: pass


class RFDonglePage:
    def __init__(self,parent,root,demo=False,prepare=None,released=None):
        import tkinter as tk
        from tkinter import ttk
        self.parent,self.demo=parent,demo
        self.prepare,self.released=prepare,released
        self.results=queue.Queue()
        self.running=self.closed=False
        self.stop_event=threading.Event()
        panel=tk.Frame(parent,bg='#101c2a');panel.pack(fill='both',expand=True)
        def label(var=None,text=None,fg='white',size=12):
            widget=tk.Label(panel,textvariable=var,text=text,bg='#101c2a',fg=fg,font=('Segoe UI',size),justify='left',wraplength=1020)
            widget.pack(anchor='w',padx=22,pady=5)
        label(text='RF 2.4GHz  |  Keyboard PTX + Dongle PRX',size=21)
        label(text='FW v0.3.0.48 / v0.1.5  |  USB �E 1000 diagnostic frames',fg='#abc6d7')
        bar=tk.Frame(panel,bg='#101c2a');bar.pack(anchor='w',padx=22,pady=8)
        self.channel=tk.StringVar(value='40');self.phy=tk.StringVar(value='2')
        self.mode=tk.StringVar(value='ACK');self.power=tk.StringVar(value='0')
        self.settings=[]
        for name,var,choices,width in [('Channel',self.channel,tuple(str(i) for i in range(2,81)),5),
                                      ('PHY Mbps',self.phy,('1','2'),5),
                                      ('Mode',self.mode,('ACK','No ACK'),9),
                                      ('TX dBm',self.power,('0','-4','-8'),5)]:
            tk.Label(bar,text=name,bg='#101c2a',fg='white').pack(side='left',padx=(0,4))
            box=ttk.Combobox(bar,textvariable=var,values=choices,width=width,state='readonly')
            box.pack(side='left',padx=(0,14));self.settings.append(box)
        controls=tk.Frame(panel,bg='#101c2a');controls.pack(anchor='w',padx=22,pady=10)
        self.start_btn=ttk.Button(controls,text='Start TX + RX',command=lambda:self.request('start'),style='Accent.TButton')
        self.stop_btn=ttk.Button(controls,text='Stop TX + RX',command=lambda:self.request('stop'))
        self.refresh_btn=ttk.Button(controls,text='Refresh',command=lambda:self.request('refresh'))
        self.rx_btn=ttk.Button(controls,text='Start RX only',command=lambda:self.request('rx'))
        for b in (self.start_btn,self.stop_btn,self.refresh_btn,self.rx_btn):b.pack(side='left',padx=(0,8))
        self.status=tk.StringVar(value='Connect both PCBA by USB.')
        self.tx=tk.StringVar(value='Keyboard PTX: --')
        self.rx=tk.StringVar(value='Dongle PRX: --')
        self.stats=tk.StringVar(value='Sequence comparison: --')
        label(var=self.status,fg='#80ddc5',size=16)
        label(var=self.tx);label(var=self.rx);label(var=self.stats,fg='#abc6d7')
        label(text='Diagnostic frames only. No ACK mode reports local TX completion, not radio ACK. RSSI not calibrated.',fg='#abc6d7')
        parent.bind('<Destroy>',self._destroy,add='+');parent.after(100,self.poll)

    def _destroy(self,event):
        if event.widget is self.parent:
            self.closed=True;self.cancel()

    def cancel(self):self.stop_event.set()

    def buttons(self):
        for b in (self.start_btn,self.refresh_btn,self.rx_btn):
            b.configure(state='disabled' if self.running else 'normal')
        self.stop_btn.configure(state='disabled' if self.stop_event.is_set() and self.running else 'normal')
        for box in self.settings:box.configure(state='disabled' if self.running else 'readonly')

    def request(self,action):
        if self.demo:
            self.status.set('Demo: no hardware requests.');return
        if self.running:
            if action=='stop':self.cancel();self.status.set('Stopping...');self.buttons()
            return
        self.running=True;self.stop_event.clear();self.buttons()
        try:
            cfg=settings(int(self.channel.get()),int(self.phy.get()),int(self.mode.get()=='No ACK'),int(self.power.get()))
            lease=self.prepare() if self.prepare and action!='rx' else None
        except Exception as ex:
            self.running=False;self.buttons();self.status.set(str(ex))
            if self.released:self.released()
            return
        self.status.set('Preparing exclusive device access...')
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
                    result=synchronized_test(self.stop_event,update,cfg)
                elif action=='rx':
                    with RFSession(DONGLE) as d:
                        r=d.status()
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
        if paired and t and r and t['sent']:
            msg=f'RX / submitted: {r["rx"]/t["sent"]:.1%}'
            if not t['noack']:msg+=f'  |  ACK / submitted: {t["ok"]/t["sent"]:.1%}'
            if comparison:
                msg+=f'\nRX only {comparison["rx_only"]}  |  {"TX-completed" if t["noack"] else "ACK"} only {comparison["tx_only"]}  |  Both {comparison["both"]}  |  Neither {comparison["neither"]}'
            if diag:msg+=f'\nTimeslot failure events {diag["slots"]}  |  TX timeouts {diag["timeouts"]}  |  Configured TX {diag["power"]} dBm'
            self.stats.set(msg)

    def poll(self):
        if self.closed:return
        try:
            while True:
                kind,data=self.results.get_nowait()
                if kind=='update':self.render(*data)
                else:
                    self.running=False;self.buttons()
                    if self.released:self.released()
                    self.status.set(data if kind=='done' else 'Error: '+data+' | Refresh before retrying.')
        except queue.Empty:pass
        self.parent.after(100,self.poll)
