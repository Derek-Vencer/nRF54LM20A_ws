"""Independent Dongle diagnostic transport. Never opens keyboard PID 9000."""
import queue
import threading
import tkinter as tk
from tkinter import ttk
from rf_status import decode_rf_status, channel_text

VID, PID, PAGE, USAGE = 0x195d, 0x9001, 0xff61, 0x71

def query_dongle(command=0, hid_module=None):
    if command not in (0, 1, 2):
        raise ValueError("Invalid RF diagnostic command")
    if hid_module is None:
        import hid as hid_module
    entries = [d for d in hid_module.enumerate(VID, PID)
               if (d.get('vendor_id'), d.get('product_id'), d.get('usage_page'), d.get('usage'))
               == (VID, PID, PAGE, USAGE)]
    if len(entries) != 1:
        raise RuntimeError(f"Connect exactly one RF Dongle diagnostic interface (195D:9001); found {len(entries)}.")
    device = hid_module.device()
    try:
        device.open_path(entries[0]['path'])
        request = bytes([0]) + b'RFQ1' + bytes([command]) + bytes(27)
        if device.write(request) != len(request):
            raise RuntimeError("Dongle request incomplete")
        response = bytes(device.read(33, 3000))
        if len(response) == 33 and response[0] == 0:
            response = response[1:]
        if len(response) == 32 and response[:4] == b'RFE1':
            raise RuntimeError(f"Dongle rejected command: rc={int.from_bytes(response[4:8], 'little', signed=True)}")
        return decode_rf_status(response)
    finally:
        device.close()

class RFDonglePage:
    def __init__(self, parent, root, demo=False):
        self.parent, self.demo = parent, demo
        self.results = queue.Queue()
        self.buttons = []
        self.running = False
        panel = tk.Frame(parent, bg='#101c2a')
        panel.pack(fill='both', expand=True)
        tk.Label(panel, text='RF 2.4GHz DONGLE', bg='#101c2a', fg='white',
                 font=('Segoe UI', 22, 'bold')).pack(anchor='w', padx=22, pady=(22,8))
        tk.Label(panel, text='195D:9001 | Vendor HID | 30-second receive-only engineering probe',
                 bg='#101c2a', fg='#abc6d7').pack(anchor='w', padx=22)
        bar = tk.Frame(panel, bg='#101c2a')
        bar.pack(fill='x', padx=22, pady=18)
        for caption, cmd in [('Refresh',0),('Start 30s RF test',1),('Stop RF test',2)]:
            button = ttk.Button(bar,text=caption,command=lambda c=cmd:self.request(c))
            button.pack(side='left', padx=(0,8))
            self.buttons.append(button)
        self.values = tk.StringVar(value='Not read')
        self.detail = tk.StringVar(value='No data. Connect Dongle and select Refresh.')
        tk.Label(panel,textvariable=self.values,bg='#101c2a',fg='#80ddc5',
                 font=('Segoe UI',16,'bold'),justify='left').pack(anchor='w',padx=22,pady=8)
        tk.Label(panel,textvariable=self.detail,bg='#101c2a',fg='white',
                 font=('Segoe UI',12),justify='left',wraplength=900).pack(anchor='w',padx=22,pady=8)
        tk.Label(panel,text='Diagnostic frames only; no authenticated pairing, keyboard input forwarding, PER, battery or RF DFU yet.',
                 bg='#101c2a',fg='#abc6d7',wraplength=900,justify='left').pack(anchor='w',padx=22,pady=15)
        self.parent.after(100,self.poll)

    def request(self, cmd):
        if self.running:return
        if self.demo:
            self.detail.set('Demo: no hardware request or simulated telemetry.')
            return
        self.running=True
        self.values.set('Reading Dongle...')
        for button in self.buttons:button.configure(state='disabled')
        def worker():
            try:self.results.put((True,query_dongle(cmd)))
            except Exception as error:self.results.put((False,str(error)))
        threading.Thread(target=worker,daemon=True).start()

    def poll(self):
        try:
            ok, result=self.results.get_nowait()
        except queue.Empty:
            pass
        else:
            self.running=False
            for button in self.buttons:button.configure(state='normal')
            if not ok:
                self.values.set('Status unavailable')
                self.detail.set(result + ' | Refresh to inspect actual state before retrying.')
            else:
                self.values.set(channel_text(result))
                rx=result['rx'] if result['rx'] is not None else '--'
                phy=result['phy_mbps'] if result['phy_mbps'] is not None else '--'
                self.detail.set(f'PHY: {phy} Mbps\nAccepted unique diagnostic RX frames: {rx}\n'
                                'RSSI: unavailable (not calibrated)\nPairing: not implemented')
        self.parent.after(100,self.poll)
