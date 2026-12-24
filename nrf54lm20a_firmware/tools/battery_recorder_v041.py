"""Read-only battery recorder for nRF54LM20A Keyboard Test v0.1.41."""
import csv
import datetime as dt
import re
import struct
import time
from pathlib import Path
import tkinter as tk
from tkinter import ttk, filedialog, messagebox

FIELDS = ("u8v", "u8i", "u6v", "u6i", "vbus", "ibus")
INTERVALS = (1, 5, 10, 30, 60)
MODES = ("USB Charging", "USB Non-charging", "Wireless Discharge")
AUTO = "Auto Detect"
RTT = "J-Link RTT file"
def gap_limit(a,b):
    requested=max(a["interval_s"],b["interval_s"])
    # BLE transactions may span several connection intervals. Estimate only bounded
    # adjacent observations, never bridge long gaps, reconnects or invalid samples.
    return max(5.0,requested*1.5) if a["source"].startswith("Bluetooth BT") else requested*1.5

def integrate_rows(rows,v,i):
    mah=wh=covered=span=0.0
    periods=[]
    for a,b in zip(rows,rows[1:]):
        seconds=b["elapsed_s"]-a["elapsed_s"]
        if seconds<=0:continue
        span+=seconds
        if a["segment"]!=b["segment"] or a["source"]!=b["source"]:continue
        periods.append(seconds)
        if seconds>gap_limit(a,b) or any(r[k] is None for r in (a,b) for k in (v,i)):continue
        covered+=seconds
        mah+=(a[i]+b[i])*seconds/7200
        wh+=(a[v]*a[i]+b[v]*b[i])*seconds/7.2e9
    return mah,wh,covered,span,periods
COMBINED = "USB VIN + Battery (U8)"
COMBINED_U6 = "USB VIN + Charger (U6)"
VOLTAGE_LIMITS = (0.0, 5.5)
PAIRS = {COMBINED: ("u8v", "u8i"), COMBINED_U6: ("u6v", "u6i"),
         "Battery (U8)": ("u8v", "u8i"), "Charger (U6)": ("u6v", "u6i"),
         "USB input (U6)": ("vbus", "ibus")}
PATTERN = re.compile(r"\[POWER_SAMPLE\] t=(\d+) mode=(USB|WIRELESS_USB|BATTERY_REQUEST) ext=([01]) chg=([01]) "
                     r"u8v=(\d+) u8i=(-?\d+) u6v=(-?\d+) u6i=(-?\d+) vbus=(-?\d+) ibus=(-?\d+) adc_t=(\d+) valid=([0-9a-fA-F]{2})(?![0-9a-fA-F])")

def view_category(view, rows):
    return (rows[-1]["category"] if rows else MODES[1]) if view == AUTO else view

def chart_series(channel):
    v, i = PAIRS[channel]
    if channel in (COMBINED, COMBINED_U6):
        sensor = "U8" if channel == COMBINED else "U6"
        return (("vbus", "USB VIN (U6)", "#68dfae"), (v, f"Battery voltage ({sensor})", "#55b5ff")), (i, f"Battery current ({sensor})", "#f18b54")
    if channel == "USB input (U6)":
        return ((v, "USB VIN (U6)", "#68dfae"),), (i, "USB input current (U6)", "#f18b54")
    return ((v, "Battery voltage", "#55b5ff"),), (i, "Battery current" if channel == "Battery (U8)" else "Charge current", "#f18b54")

def configure_chart_axes(left, right):
    left.set_yticks([n / 2 for n in range(12)])
    left.set_ylim(*VOLTAGE_LIMITS)
    left.yaxis.set_label_position("left")
    left.yaxis.tick_left()
    right.yaxis.set_label_position("right")
    right.yaxis.tick_right()

def decode(line):
    m = PATTERN.search(line)
    if not m:
        return None
    t, mode, ext, chg, *rest = m.groups()
    mask = int(rest[-1], 16)
    if mask & ~63:
        return None
    if mode == "BATTERY_REQUEST":
        if ext != "0" or chg != "0":
            return None
        category = MODES[2]
        mask &= 3
    else:
        if ext != "1":
            return None
        category = MODES[0] if chg == "1" else MODES[1]
    values = {k: int(v) if mask & (1 << i) else None
              for i, (k, v) in enumerate(zip(FIELDS, rest[:6]))}
    return dict(device_ms=int(t), mode=mode, category=category, external=int(ext),
                charge_enabled=int(chg), adc_ms=int(rest[6]), valid=mask, **values)

POWER_TELEMETRY_CMD = 0x03
def decode_power_report(data):
    if len(data) != 32 or data[:4] != b"PWR\x01" or any(data[28:]):
        raise ValueError("Invalid PWR01 report")
    _, mode, ext, chg, mask, t, adc_t, u8v, u8i, u6v, u6i, vbus, ibus = struct.unpack("<4sBBBBIIHhHhHh4x", data)
    if mode == 0:
        if any(data[4:]): raise ValueError("Invalid empty PWR01")
        return None
    if mode not in (1, 2, 3) or ext not in (0,1) or chg not in (0,1) or mask & ~63:
        raise ValueError("Invalid PWR01 state")
    name = {1:"USB", 2:"WIRELESS_USB", 3:"BATTERY_REQUEST"}[mode]
    sample = decode(f"[POWER_SAMPLE] t={t} mode={name} ext={ext} chg={chg} u8v={u8v} u8i={u8i} u6v={u6v} u6i={u6i} vbus={vbus} ibus={ibus} adc_t={adc_t} valid={mask:02x}")
    if sample is None: raise ValueError("Inconsistent PWR01 mode")
    return sample

class RecordStore:
    def __init__(self, interval=5):
        self.interval = interval
        self.rows = []
        self.last = None
        self.segment = 0
        self.elapsed = 0.0
        self.last_host = None
    def boundary(self):
        self.last = None
        self.segment += 1
    def append(self, sample, source):
        if sample is None:
            return False
        s = dict(sample)
        previous = self.last
        if previous and source == previous["source"]:
            delta = s["device_ms"] - previous["device_ms"]
            if delta == 0:
                return False
            if delta < 0:
                self.boundary()
                previous = None
            elif s["category"] == previous["category"] and delta < self.interval * 1000:
                return False
            else:
                self.elapsed += delta / 1000
                if s["category"] != previous["category"]:
                    self.segment += 1
                if s["adc_ms"] == previous["adc_ms"]:
                    for k in FIELDS[2:]:
                        s[k] = None
                    s["valid"] &= 3
        elif previous:
            self.boundary()
            previous = None
        if previous is None and self.rows:
            self.elapsed = self.rows[-1]["elapsed_s"] + max(0, time.monotonic() - self.last_host)
        s.update(source=source, segment=self.segment, elapsed_s=self.elapsed,
                 host_time=dt.datetime.now().astimezone().isoformat(timespec="seconds"),
                 interval_s=self.interval)
        self.last_host = time.monotonic()
        self.rows.append(s)
        self.last = s
        return True
    def export_csv(self, path):
        fields = ("host_time", "elapsed_s", "device_ms", "segment", "source", "category", "mode",
                  "external", "charge_enabled", "interval_s", "adc_ms", "valid", "soc", *FIELDS)
        with open(path, "w", encoding="utf-8-sig", newline="") as f:
            writer = csv.DictWriter(f, fieldnames=fields)
            writer.writeheader()
            writer.writerows(self.rows)

class BatteryRecorder:
    def __init__(self, parent, root, demo=False, on_usb_watch=lambda enabled,interval:None):
        self.parent, self.root, self.demo = parent, root, demo
        self.on_usb_watch = on_usb_watch
        self.api_available = False
        self.link_source = "USB HID"
        self.store = RecordStore()
        self.running = False
        self.tail = None
        self.partial = b""
        self.path = None
        self.dirty = True
        self.source = tk.StringVar(value="DEMO (simulated)" if demo else "USB HID")
        self.interval = tk.StringVar(value="5")
        self.mode = tk.StringVar(value=AUTO)
        self.measure = tk.StringVar(value=COMBINED)
        self.usb_measure = COMBINED
        self.was_wireless = False
        self.status = tk.StringVar(value="Ready. Firmware v0.3.0.28+ required.")
        self.metrics = tk.StringVar(value="Voltage --   Current --   Power --")
        self.summary = tk.StringVar(value="No data")
        controls = ttk.Frame(parent, padding=(14, 12))
        controls.pack(fill="x")
        ttk.Label(controls, text="Data source").pack(side="left")
        self.src = ttk.Combobox(controls, textvariable=self.source, values=("DEMO (simulated)", "J-Link RTT file") if demo else ("USB HID", "J-Link RTT file"), state="readonly", width=16)
        self.src.pack(side="left", padx=6)
        ttk.Button(controls, text="Select RTT log", command=self.choose_file).pack(side="left", padx=3)
        ttk.Label(controls, text="Interval (s)").pack(side="left", padx=(14,3))
        self.intbox = ttk.Combobox(controls, textvariable=self.interval, values=INTERVALS, state="readonly", width=5)
        self.intbox.pack(side="left", padx=3)
        self.start_btn = ttk.Button(controls, text="Start recording", command=self.start, style="Accent.TButton")
        self.start_btn.pack(side="left", padx=6)
        ttk.Button(controls, text="Stop", command=self.stop).pack(side="left")
        ttk.Button(controls, text="Clear", command=self.clear).pack(side="left", padx=3)
        graph_controls = ttk.Frame(parent, padding=(14, 4))
        graph_controls.pack(fill="x")
        ttk.Label(graph_controls, text="View").pack(side="left")
        self.modebox = ttk.Combobox(graph_controls, textvariable=self.mode, values=(AUTO, *MODES), state="readonly", width=23)
        self.modebox.pack(side="left", padx=6)
        self.pairbox = ttk.Combobox(graph_controls, textvariable=self.measure, values=tuple(PAIRS), state="readonly", width=25)
        self.pairbox.pack(side="left", padx=6)
        self.modebox.bind("<<ComboboxSelected>>", self.on_mode)
        self.pairbox.bind("<<ComboboxSelected>>", lambda _: self.redraw())
        ttk.Button(graph_controls, text="Export CSV", command=self.csv).pack(side="right", padx=3)
        ttk.Button(graph_controls, text="Export chart", command=self.export_chart).pack(side="right", padx=3)
        ttk.Label(parent, textvariable=self.metrics, font=("Segoe UI", 19, "bold"), padding=(14, 8)).pack(anchor="w")
        self.figure = None
        try:
            from matplotlib.figure import Figure
            from matplotlib.backends.backend_tkagg import FigureCanvasTkAgg
            self.figure = Figure(figsize=(10, 4), dpi=100, facecolor="#142233")
            self.ax = self.figure.add_subplot(111)
            self.right = self.ax.twinx()
            self.plot = FigureCanvasTkAgg(self.figure, master=parent)
            self.plot.get_tk_widget().pack(fill="both", expand=True, padx=14)
            self.plot.mpl_connect("motion_notify_event", self.hover)
        except ImportError:
            ttk.Label(parent, text="Chart requires matplotlib. Install: py -3.11 -m pip install matplotlib", padding=20).pack(fill="both", expand=True)
        ttk.Label(parent, textvariable=self.summary, padding=(14,6)).pack(anchor="w")
        ttk.Label(parent, textvariable=self.status, padding=(14,6), wraplength=1050).pack(anchor="w")
        self.redraw()
        root.after(250, self.tick)
    def on_mode(self, _=None):
        self.redraw()
    def sync_measurement(self, category):
        wireless = category == MODES[2]
        if wireless and not self.was_wireless:
            self.usb_measure = self.measure.get()
        if wireless:
            self.pairbox.configure(values=("Battery (U8)",))
            self.measure.set("Battery (U8)")
        else:
            self.pairbox.configure(values=tuple(PAIRS))
            if self.was_wireless:
                self.measure.set(self.usb_measure)
        self.was_wireless = wireless
    def choose_file(self):
        if self.running:
            messagebox.showinfo("Battery recorder", "Stop recording before changing source.", parent=self.root)
            return
        path = filedialog.askopenfilename(parent=self.root, title="Select J-Link RTT Viewer log", filetypes=(("Log files", "*.txt *.log"), ("All files", "*.*")))
        if path:
            self.path = Path(path)
            self.source.set("J-Link RTT file")
            self.status.set(str(self.path))
    def start(self):
        if self.running:
            return
        self.store.interval = int(self.interval.get())
        self.store.boundary()
        if self.source.get() == "J-Link RTT file":
            if not self.path:
                self.choose_file()
            if not self.path:
                return
            try:
                self.tail = self.path.open("rb")
                self.tail.seek(0, 2)
                self.partial = b""
                # Skip a partially written line at the selected start offset.
                size = self.tail.tell()
                if size:
                    self.tail.seek(-1, 2)
                    last = self.tail.read(1)
                    if last != b"\n":
                        self.partial = b"discard until newline "
            except OSError as e:
                self.status.set(str(e)); return
        self.running = True
        self.on_usb_watch(self.source.get() not in (RTT,"DEMO (simulated)"), self.store.interval)
        self.src.configure(state="disabled")
        self.intbox.configure(state="disabled")
        self.start_btn.configure(state="disabled")
        self.status.set("Recording new firmware samples; no fabricated or repeated values.")
    def stop(self):
        self.running = False
        self.on_usb_watch(False, self.store.interval)
        if self.tail:
            self.tail.close()
            self.tail = None
        self.src.configure(state="readonly")
        self.intbox.configure(state="readonly")
        self.start_btn.configure(state="normal")
        self.status.set(f"Stopped. {len(self.store.rows)} records retained.")
        self.redraw()
    def clear(self):
        if self.running:
            self.stop()
        if self.store.rows and not messagebox.askyesno("Clear recorder", "Clear recorded samples?", parent=self.root):
            return
        self.store = RecordStore(int(self.interval.get()))
        self.redraw()
    def set_api_available(self, enabled, source=None):
        self.api_available = bool(enabled)
        if source is None or self.demo:return
        previous=self.link_source
        self.link_source=source
        if self.source.get()!=RTT and self.source.get()!="DEMO (simulated)":
            if previous!=source:self.store.boundary()
            self.source.set(source)
        self.src.configure(values=(source,RTT))
    def feed(self, line, source="USB HID"):
        if source == "USB HID" and self.api_available:
            return  # Never mix debug duplicates into independent API sessions.
        self.feed_sample(decode(line), source)
    def feed_api(self, sample):
        if self.api_available:
            self.feed_sample(sample, getattr(self,"link_source","USB HID"))
    def feed_sample(self, sample, source):
        if not self.running or self.source.get() != source:
            return
        if self.store.append(sample, source):
            self.dirty = True
            channel = source + " API" if source != RTT and self.api_available else source
            self.status.set(f"Recording: {len(self.store.rows)} samples | {channel} | {self.store.rows[-1]['category']}")
    def usb_disconnected(self):
        self.api_available = False
        if self.running and self.source.get() not in (RTT,'DEMO (simulated)'):
            self.store.boundary()
            self.status.set('Keyboard disconnected; waiting for new samples.')
    def tick(self):
        if self.running and self.tail:
            try:
                if self.path.stat().st_size < self.tail.tell():
                    self.tail.seek(0); self.partial = b""; self.store.boundary()
                data = self.tail.read(65536)
                if data:
                    parts = (self.partial + data).split(b"\n")
                    self.partial = parts.pop()[-4096:]
                    for line in parts:
                        if not line.startswith(b"discard until newline "):
                            self.feed(line.decode("utf-8", "replace"), "J-Link RTT file")
            except OSError as e:
                self.stop(); self.status.set(str(e))
        if self.running and self.demo and self.source.get() == "DEMO (simulated)":
            t = int(time.monotonic()*1000)
            self.feed(f"[POWER_SAMPLE] t={t} mode=USB ext=1 chg=1 u8v=4010 u8i=400 u6v=4020 u6i=405 vbus=5100 ibus=420 adc_t={t} valid=3f", "DEMO (simulated)")
        if self.dirty:
            self.redraw()
        self.root.after(250, self.tick)
    def rows(self):
        return [r for r in self.store.rows if r["category"] == view_category(self.mode.get(), self.store.rows)]
    def redraw(self):
        self.dirty = False
        category = view_category(self.mode.get(), self.store.rows)
        self.sync_measurement(category)
        rows = self.rows()
        v, i = PAIRS[self.measure.get()]
        combined = self.measure.get() in (COMBINED, COMBINED_U6)
        if rows:
            r = rows[-1]
            a, b = r[v], r[i]
            power = "--" if a is None or b is None else f"{a*b/1e6:+.3f} W"
            vin = r["vbus"]
            voltage = "--" if a is None else f"{a/1000:.3f} V"
            current = "--" if b is None else f"{b:+d} mA"
            if combined:
                vin_text = "--" if vin is None else f"{vin/1000:.3f} V"
                self.metrics.set(f"USB VIN {vin_text}    Battery {voltage}    Battery current {current}    Power {power}")
            else:
                self.metrics.set(f"Voltage {voltage}     Current {current}     Power {power}" + (f"     SOC {r['soc']}%" if r.get("soc") is not None else "     SOC --" if r["source"].startswith("Bluetooth BT") else ""))
        else:
            self.metrics.set("USB VIN --    Battery --    Battery current --" if combined else "Voltage --    Current --    Power --")
        vs = [r[v] for r in rows if r[v] is not None]
        cs = [r[i] for r in rows if r[i] is not None]
        stats = lambda a: "--" if not a else f"{min(a):.0f} / {sum(a)/len(a):.1f} / {max(a):.0f}"
        mah,wh,covered,span,periods=integrate_rows(rows,v,i)
        cadence=f"{sum(periods)/len(periods):.2f}s avg" if periods else "--"
        coverage=f"{covered/span*100:.0f}%" if span else "--"
        expected=sum(max(1.0,(b["elapsed_s"]-a["elapsed_s"])/max(a["interval_s"],b["interval_s"])) for a,b in zip(rows,rows[1:]) if a["segment"]==b["segment"] and a["source"]==b["source"])
        valid_pairs=sum(1 for a,b in zip(rows,rows[1:]) if a["segment"]==b["segment"] and a["source"]==b["source"] and all(r[k] is not None for r in (a,b) for k in (v,i)))
        rate=f"{min(100,100*valid_pairs/expected):.0f}%" if expected else "--"
        estimate=f"{mah:+.2f} mAh / {wh:+.3f} Wh" if covered else "-- (no covered interval)"
        self.summary.set(f"{len(rows)} points | Voltage min/avg/max (mV): {stats(vs)} | Current (mA): {stats(cs)} | Estimated {estimate}\nActual interval {cadence} | Valid capture {rate} | Integration coverage {coverage}")
        if self.figure is None:
            return
        self.ax.clear(); self.right.clear()
        for ax in (self.ax,self.right):
            ax.set_facecolor("#142233")
            ax.tick_params(colors="#c6d6e5")
            for spine in ax.spines.values():spine.set_color("#536b80")
        volt_series, current_series = chart_series(self.measure.get())
        xs = []
        values = {field: [] for field, _, _ in (*volt_series, current_series)}
        prev = None
        for r in rows:
            if prev and (r["segment"]!=prev["segment"] or r["source"]!=prev["source"] or r["elapsed_s"]-prev["elapsed_s"]>gap_limit(prev,r)):
                xs.append(float("nan"))
                for samples in values.values(): samples.append(float("nan"))
            xs.append(r["elapsed_s"])
            for field, _, _ in volt_series:
                values[field].append(float("nan") if r[field] is None else r[field]/1000)
            field = current_series[0]
            values[field].append(float("nan") if r[field] is None else r[field])
            prev = r
        for field, label, color in volt_series:
            self.ax.plot(xs, values[field], color=color, linewidth=1.8, marker=".", markersize=3, label=label)
        field, label, color = current_series
        self.right.plot(xs, values[field], color=color, linewidth=1.8, marker=".", markersize=3, label=label)
        self.ax.set_title(f"{category} | {self.measure.get()}", color="#c6d6e5")
        self.ax.set_xlabel("Elapsed time (s)", color="#c6d6e5")
        self.ax.set_ylabel("Voltage (V)", color="#55b5ff")
        self.right.set_ylabel("Current (mA)", color="#f18b54")
        configure_chart_axes(self.ax, self.right)
        self.ax.grid(alpha=.20)
        self.ax.legend(loc="upper left"); self.right.legend(loc="upper right")
        self.figure.tight_layout()
        self.plot.draw_idle()
    def hover(self,event):
        if event.xdata is None:
            return
        rows=self.rows()
        if not rows:
            return
        r=min(rows,key=lambda r:abs(r["elapsed_s"]-event.xdata))
        v,i=PAIRS[self.measure.get()]
        vin = f"VIN {r['vbus']} mV | " if self.measure.get() in (COMBINED, COMBINED_U6) else ""
        self.status.set(f"Cursor {r['elapsed_s']:.1f}s | {vin}{r[v]} mV | {r[i]} mA | {r['mode']} | sample {r['device_ms']} ms")
    def csv(self):
        path=filedialog.asksaveasfilename(parent=self.root,defaultextension=".csv",filetypes=(("CSV","*.csv"),))
        if path:
            try:self.store.export_csv(path);self.status.set("Saved "+path)
            except OSError as e:messagebox.showerror("Export CSV",str(e),parent=self.root)
    def export_chart(self):
        if self.figure is None:
            messagebox.showerror("Export chart","Install matplotlib first.",parent=self.root);return
        path=filedialog.asksaveasfilename(parent=self.root,defaultextension=".png",filetypes=(("PNG","*.png"),("SVG","*.svg")))
        if path:
            try:self.redraw();self.figure.savefig(path,dpi=160);self.status.set("Saved "+path)
            except (OSError,ValueError) as e:messagebox.showerror("Export chart",str(e),parent=self.root)

def selftest():
    import tempfile
    assert VOLTAGE_LIMITS == (0.0, 5.5)
    report=struct.pack("<4sBBBBIIHhHhHh4x",b"PWR\x01",1,1,0,0x37,1234,1200,4021,-5,4032,0,5145,44)
    sample=decode_power_report(report)
    assert sample["vbus"]==5145 and sample["u8i"]==-5 and sample["u6i"] is None and sample["category"]==MODES[1]
    assert decode_power_report(b"PWR\x01"+bytes(28)) is None
    try: decode_power_report(report[:-1])
    except ValueError: pass
    else: raise AssertionError("short PWR report accepted")
    try: decode_power_report(report[:4]+bytes((3,))+report[5:])
    except ValueError: pass
    else: raise AssertionError("inconsistent mode accepted")
    voltage, current = chart_series(COMBINED)
    assert [item[0] for item in voltage] == ["vbus", "u8v"] and current[0] == "u8i"
    assert [item[0] for item in chart_series("Battery (U8)")[0]] == ["u8v"]
    assert [item[0] for item in chart_series(COMBINED_U6)[0]] == ["vbus", "u6v"]
    assert chart_series(COMBINED_U6)[1][0] == "u6i"
    assert view_category(AUTO, []) == MODES[1]
    record="[POWER_SAMPLE] t=1000 mode=USB ext=1 chg=1 u8v=4000 u8i=400 u6v=4010 u6i=390 vbus=5100 ibus=450 adc_t=1000 valid=3f"
    s=decode(record);assert s["category"]==MODES[0] and s["u8i"]==400 and s["ibus"]==450
    store=RecordStore(5);assert store.append(s,"USB HID")
    assert not store.append(decode(record.replace("t=1000","t=2000",1)),"USB HID")
    assert store.append(decode(record.replace("t=1000","t=6000",1)),"USB HID")
    assert store.rows[-1]["u6i"] is None
    idle=decode(record.replace("chg=1","chg=0").replace("valid=3f","valid=37"))
    assert idle["category"]==MODES[1] and idle["u6i"] is None
    assert view_category(AUTO, [s, idle]) == MODES[1]
    assert view_category(MODES[0], [s, idle]) == MODES[0]
    wireless=decode(record.replace("mode=USB ext=1 chg=1","mode=BATTERY_REQUEST ext=0 chg=0").replace("u8i=400","u8i=-125"))
    assert wireless["category"]==MODES[2] and wireless["u8i"]==-125 and wireless["vbus"] is None
    assert view_category(AUTO, [s, idle, wireless]) == MODES[2]
    assert decode(record.replace("valid=3f","valid=ff")) is None
    for interval in INTERVALS:
        test=RecordStore(interval);assert test.append(s,'USB HID')
        assert not test.append(s,'USB HID')
        assert test.append(dict(s,device_ms=1000+interval*1000),'USB HID')
        assert test.rows[-1]['elapsed_s']==interval
    store.boundary();assert store.append(wireless,"J-Link RTT file")
    with tempfile.TemporaryDirectory() as folder:
        path=Path(folder)/"record.csv";store.export_csv(path)
        with path.open(encoding="utf-8-sig") as f:
            data=list(csv.DictReader(f));assert len(data)==3 and data[-1]["u8i"]=="-125"
    from unittest.mock import Mock
    api_rec = BatteryRecorder.__new__(BatteryRecorder)
    api_rec.running = True; api_rec.demo = False
    api_rec.source = Mock(); api_rec.source.get.return_value = "USB HID"
    api_rec.api_available = True
    api_rec.store = RecordStore(1); api_rec.status = Mock(); api_rec.dirty = False
    api_rec.feed(record) # echoed Debug HID must not be mixed with API samples.
    assert not api_rec.store.rows
    api_rec.feed_api(sample)
    assert len(api_rec.store.rows)==1 and api_rec.store.rows[0]["u8i"]==-5
    api_rec.feed_api(sample)
    assert len(api_rec.store.rows)==1
    api_rec.set_api_available(False)
    api_rec.feed_api(sample)
    assert len(api_rec.store.rows)==1
    api_rec.store = RecordStore(1)
    api_rec.feed(record)
    assert len(api_rec.store.rows)==1 # v0.3.0.28 fallback
    recorder = BatteryRecorder.__new__(BatteryRecorder)
    recorder.store = RecordStore(1)
    recorder.store.append(idle, "USB HID")
    recorder.mode = Mock(); recorder.mode.get.return_value = AUTO
    recorder.measure = Mock(); recorder.measure.get.return_value = COMBINED
    recorder.pairbox = Mock(); recorder.metrics = Mock(); recorder.summary = Mock()
    recorder.usb_measure = COMBINED; recorder.was_wireless = False
    recorder.figure = Mock(); recorder.ax = Mock(); recorder.right = Mock(); recorder.plot = Mock()
    recorder.ax.spines = {}; recorder.right.spines = {}
    recorder.redraw()
    assert recorder.ax.plot.call_count == 2 and recorder.right.plot.call_count == 1
    assert recorder.ax.plot.call_args_list[0].args[1] == [5.1]
    assert recorder.ax.plot.call_args_list[1].args[1] == [4.0]
    assert recorder.right.plot.call_args.args[1] == [400]
    recorder.ax.set_ylim.assert_called_once_with(0.0, 5.5)
    recorder.right.yaxis.set_label_position.assert_called_once_with("right")
    ble=RecordStore(1)
    for t in (1000,4000,8000,18000):
        assert ble.append(dict(wireless,device_ms=t,soc=80),"Bluetooth BT1")
    q,e,cov,span,periods=integrate_rows(ble.rows,"u8v","u8i")
    assert q<0 and e<0 and cov==7 and span==17 and periods==[3,4,10]
    ble.boundary()
    assert ble.append(dict(wireless,device_ms=20000),"Bluetooth BT2")
    assert integrate_rows(ble.rows,"u8v","u8i")[2]==7
    api_rec.link_source="USB HID";api_rec.src=Mock()
    api_rec.set_api_available(True,"Bluetooth BT1")
    api_rec.source.set.assert_called_with("Bluetooth BT1")
    api_rec.source.get.return_value="Bluetooth BT1"
    api_rec.feed_api(dict(wireless,device_ms=5000,soc=80))
    assert api_rec.store.rows[-1]["source"]=="Bluetooth BT1" and api_rec.store.rows[-1]["soc"]==80
    print("[BATTERY_RECORDER_SELFTEST] PASS USB/RTT parser, mode routing, validity, signed current, cadence, CSV, triple traces, fixed axes, PWR01 and API/debug routing")
