"""Persistent HID session for bounded RF engineering tests; no keyboard PID access."""
import math
import queue
import threading
import time
import tkinter as tk
from tkinter import ttk
from rf_status import decode_rf_status, channel_text

VID, PID, PAGE, USAGE = 0x195d, 0x9001, 0xff61, 0x71
POLL_SECONDS = 0.5
WINDOW_SECONDS = 30.0


class DongleSession:
    def __init__(self, hid_module=None):
        self.hid_module = hid_module
        self.device = None

    def __enter__(self):
        hid_module = self.hid_module
        if hid_module is None:
            import hid as hid_module
        entries = [d for d in hid_module.enumerate(VID, PID)
                   if (d.get('vendor_id'), d.get('product_id'),
                       d.get('usage_page'), d.get('usage')) == (VID, PID, PAGE, USAGE)]
        if len(entries) != 1:
            raise RuntimeError(f"Connect exactly one RF Dongle diagnostic interface (195D:9001); found {len(entries)}.")
        device = hid_module.device()
        try:
            device.open_path(entries[0]['path'])
        except Exception:
            try:
                device.close()
            except Exception:
                pass
            raise
        self.device = device
        return self

    def __exit__(self, *_):
        if self.device is not None:
            device, self.device = self.device, None
            device.close()

    def query(self, command=0):
        if command not in (0, 1, 2):
            raise ValueError("Invalid RF diagnostic command")
        if self.device is None:
            raise RuntimeError("Dongle HID session is closed")
        request = bytes([0]) + b'RFQ1' + bytes([command]) + bytes(27)
        if self.device.write(request) != len(request):
            raise RuntimeError("Dongle request incomplete")
        response = bytes(self.device.read(33, 3000))
        if len(response) == 33 and response[0] == 0:
            response = response[1:]
        if len(response) == 32 and response[:4] == b'RFE1':
            raise RuntimeError(f"Dongle rejected command: rc={int.from_bytes(response[4:8], 'little', signed=True)}")
        return decode_rf_status(response)


def query_dongle(command=0, hid_module=None):
    with DongleSession(hid_module) as session:
        return session.query(command)


def run_rf_test(stop_event, on_update, hid_module=None, *, window=WINDOW_SECONDS,
                interval=POLL_SECONDS, monotonic=time.monotonic):
    """One handle, one start, serialized polling, bounded host timer and stop.
    The device's own 30-second timeout remains the fallback if the host disconnects.
    on_update receives reported status and an approximate host-side countdown.
    """
    if window <= 0 or interval <= 0:
        raise ValueError("RF test timing must be positive")
    with DongleSession(hid_module) as session:
        status = None
        stop_confirmed = False
        start_attempted = False
        try:
            if stop_event.is_set():
                return "Cancelled before RF Start."
            start_attempted = True
            status = session.query(1)
            deadline = monotonic() + window
            while True:
                remaining = max(0.0, deadline - monotonic())
                on_update(status, remaining if status['active'] else 0.0)
                if not status['active']:
                    stop_confirmed = True
                    return ("Device reported Inactive before host countdown ended."
                            if remaining > interval else "Device reported Inactive.")
                if stop_event.is_set():
                    status = session.query(2)
                    on_update(status, 0.0)
                    if status['active']:
                        raise RuntimeError("Stop response still reports Active")
                    stop_confirmed = True
                    return "RF test stopped."
                if remaining <= 0:
                    # Inspect device state first; avoid redundant stop if it already expired.
                    status = session.query(0)
                    if status['active']:
                        status = session.query(2)
                    on_update(status, 0.0)
                    if status['active']:
                        raise RuntimeError("RF still Active after host deadline")
                    stop_confirmed = True
                    return "Host test window ended; device reports Inactive."
                if stop_event.wait(min(interval, remaining)):
                    continue
                status = session.query(0)
        finally:
            if start_attempted and not stop_confirmed and (status is None or status['active']):
                # Start might have reached firmware even if its reply was lost.
                # Best effort only; device timeout is independent of this request.
                try:
                    session.query(2)
                except Exception:
                    pass


class RFDonglePage:
    def __init__(self, parent, root, demo=False):
        self.parent, self.demo = parent, demo
        self.results = queue.Queue()
        self.buttons = []
        self.running = False
        self.session_active = False
        self.closed = False
        self.stop_event = threading.Event()
        panel = tk.Frame(parent, bg='#101c2a')
        panel.pack(fill='both', expand=True)
        tk.Label(panel, text='RF 2.4GHz DONGLE', bg='#101c2a', fg='white',
                 font=('Segoe UI', 22, 'bold')).pack(anchor='w', padx=22, pady=(22,8))
        tk.Label(panel, text='195D:9001 | Vendor HID | 30-second ESB PRX engineering test',
                 bg='#101c2a', fg='#abc6d7').pack(anchor='w', padx=22)
        bar = tk.Frame(panel, bg='#101c2a')
        bar.pack(fill='x', padx=22, pady=18)
        for caption, cmd in [('Refresh',0),('Start 30s RF test',1),('Stop RF test',2)]:
            button = ttk.Button(bar,text=caption,command=lambda c=cmd:self.request(c))
            button.pack(side='left', padx=(0,8))
            self.buttons.append(button)
        self.values = tk.StringVar(value='Not read')
        self.detail = tk.StringVar(value='No data. Connect Dongle and select Refresh.')
        self.countdown = tk.StringVar(value='RF test idle')
        tk.Label(panel,textvariable=self.values,bg='#101c2a',fg='#80ddc5',
                 font=('Segoe UI',16,'bold'),justify='left').pack(anchor='w',padx=22,pady=8)
        tk.Label(panel,textvariable=self.countdown,bg='#101c2a',fg='#abc6d7',
                 font=('Segoe UI',12),justify='left').pack(anchor='w',padx=22,pady=(0,8))
        tk.Label(panel,textvariable=self.detail,bg='#101c2a',fg='white',
                 font=('Segoe UI',12),justify='left',wraplength=900).pack(anchor='w',padx=22,pady=8)
        tk.Label(panel,text='Diagnostic frames only; automatic ESB ACK may be sent. No pairing, keyboard forwarding, PER, battery or RF DFU.',
                 bg='#101c2a',fg='#abc6d7',wraplength=900,justify='left').pack(anchor='w',padx=22,pady=15)
        parent.bind('<Destroy>', self._destroy, add='+')
        parent.after(100,self.poll)

    def _destroy(self, event):
        if event.widget is self.parent:
            self.closed = True
            self.stop_event.set()

    def cancel(self):
        self.stop_event.set()

    def _buttons(self):
        for i, button in enumerate(self.buttons):
            enabled = not self.running or (self.session_active and i == 2 and not self.stop_event.is_set())
            button.configure(state='normal' if enabled else 'disabled')

    def request(self, cmd):
        if self.demo:
            self.detail.set('Demo: no hardware request or simulated telemetry.')
            return
        if self.running:
            if cmd == 2 and self.session_active:
                self.cancel()
                self.countdown.set('Stopping...')
                self._buttons()
            return
        self.running = True
        self.session_active = cmd == 1
        self.stop_event.clear()
        self.values.set('Reading Dongle...')
        self.countdown.set('Starting RF test...' if cmd == 1 else 'Reading status...')
        self._buttons()
        def worker():
            try:
                if cmd == 1:
                    message = run_rf_test(self.stop_event,
                        lambda state, left: self.results.put(('status', (state, left))))
                    self.results.put(('done', message))
                else:
                    state = query_dongle(cmd)
                    self.results.put(('status', (state, None)))
                    self.results.put(('done', 'RF status read.'))
            except Exception as error:
                self.results.put(('error', str(error)))
        threading.Thread(target=worker, daemon=True).start()

    def _render(self, result, left):
        self.values.set(channel_text(result))
        if left is not None:
            self.countdown.set(f'{math.ceil(left)} s remaining (host estimate)' if result['active'] else 'Radio inactive')
        else:
            self.countdown.set('Radio active' if result['active'] else 'Radio inactive')
        rx = result['rx'] if result['rx'] is not None else '--'
        phy = result['phy_mbps'] if result['phy_mbps'] is not None else '--'
        self.detail.set(f'PHY: {phy} Mbps\nAccepted unique diagnostic RX frames: {rx}\n'
                        'RSSI: unavailable (not calibrated)\nPairing: not implemented')

    def poll(self):
        if self.closed:
            return
        try:
            while True:
                kind, result = self.results.get_nowait()
                if kind == 'status':
                    self._render(*result)
                else:
                    self.running = self.session_active = False
                    self._buttons()
                    if kind == 'error':
                        self.values.set('Status unavailable')
                        self.countdown.set('Test status unknown')
                        self.detail.set(result + ' | Refresh to inspect actual state before retrying.')
                    else:
                        self.countdown.set(result)
        except queue.Empty:
            pass
        self.parent.after(100,self.poll)
