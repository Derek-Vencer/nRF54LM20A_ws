#!/usr/bin/env python3
"""nRF54LM20A HID Console v0.6: module filtering, framed and legacy logs."""
import argparse
from collections import Counter, deque
import datetime
import queue
import re
import threading

VID, PID = 0x195D, 0x9000
USAGE_PAGE, USAGE = 0xFF00, 0x01
REPORT_LEN, PAYLOAD, RECORD_MAX = 64, 56, 1024
MAGIC = b'\xa5\x5a'
START, END, TRUNCATED = 1, 2, 4
DEFAULT_HIDDEN = {'ALIVE', 'HID', 'DEBUG', 'USB_DEBUG', 'USB_STATUS', 'MATRIX', 'NRF54LM20A_DEBUG'}
MODULES = DEFAULT_HIDDEN | {'BOOT', 'INIT', 'USB', 'MATRIX_RAW', 'PRINTK', 'HOST',
                            'HID_SELFTEST', 'MATRIX_PROBE_SELFTEST', 'RGB', 'LCD', 'BLE', 'RF', 'DFU'}
HISTORY_MAX = 10000


def is_debug(info):
    return (info.get('vendor_id'), info.get('product_id'),
            info.get('usage_page'), info.get('usage')) == (VID, PID, USAGE_PAGE, USAGE)


def clean_text(raw):
    text = raw.decode('utf-8', errors='replace').replace('\r\n', '\n').replace('\r', '\n')
    # Keep line breaks and tabs, never send terminal control characters to the viewer.
    return ''.join(c if c in '\n\t' or c.isprintable() else '\ufffd' for c in text).strip('\n')


class ReportDecoder:
    def __init__(self):
        self.reset()

    def reset(self):
        self.expected = None
        self.partial = None

    def feed(self, data):
        raw = bytes(data)
        if len(raw) == 65 and raw[0] == 0:
            raw = raw[1:]
        if len(raw) != REPORT_LEN:
            self.reset()
            raise ValueError(f'Unexpected HID length: {len(raw)}')
        if raw[:2] != MAGIC:
            self.reset()
            legacy = raw.rstrip(b'\x00')
            if not legacy:
                return []
            if not legacy.endswith(b'\n') or any(b < 32 or b > 126 for b in legacy[:-1]):
                raise ValueError('Invalid legacy report: ' + raw.hex(' '))
            return [clean_text(legacy)]
        version, flags = raw[2:4]
        seq = int.from_bytes(raw[4:6], 'little')
        n = raw[6]
        if (version != 1 or flags & ~7 or (flags & TRUNCATED and not flags & END)
                or not 1 <= n <= PAYLOAD or raw[7] or any(raw[8+n:])
                or (not flags & END and n != PAYLOAD)):
            self.reset()
            raise ValueError('Invalid framed HID header/padding')
        lines = []
        if self.expected is not None and seq != self.expected:
            lines.append(f'[HOST] WARN packet sequence gap expected={self.expected} got={seq}')
            self.partial = None
        self.expected = (seq + 1) & 0xffff
        if flags & START:
            if self.partial is not None:
                lines.append('[HOST] WARN incomplete record discarded')
            self.partial = bytearray()
        if self.partial is None:
            return lines
        if len(self.partial) + n > RECORD_MAX:
            self.partial = None
            raise ValueError('Framed record exceeds limit')
        self.partial.extend(raw[8:8+n])
        if flags & END:
            text = clean_text(bytes(self.partial))
            self.partial = None
            if flags & TRUNCATED:
                text += ' [TRUNCATED]'
            if text:
                lines.append(text)
        return lines


NATIVE = re.compile(r'^\s*(?:\[[^\]\n]+\]\s*)?<(dbg|inf|wrn|err)>\s+([A-Za-z0-9_/-]+)(?:[:.\s]|$)', re.I)
APP = re.compile(r'^\s*\[([A-Za-z][A-Za-z0-9_./-]*)\]')
ALARM = re.compile(r'\b(?:ERROR|FAIL(?:ED)?|FAULT|WARN(?:ING)?|TRUNCATED)\b(?!\s*=\s*0\b)|\b(?:drop|rej|reject|lost|core_drop|trunc)=[1-9][0-9]*|\brc=-[1-9][0-9]*', re.I)


def classify(text):
    native = NATIVE.match(text)
    if native:
        severity, module = native.groups()
        return module.upper(), severity.lower() in ('wrn', 'err') or bool(ALARM.search(text))
    tag = APP.match(text)
    return (tag.group(1).upper() if tag else 'PRINTK', bool(ALARM.search(text)))


class ModuleFilter:
    def __init__(self):
        self.mode = 'default'
        self.overrides = {}
        self.always_errors = True

    def enabled(self, module):
        if module in self.overrides:
            return self.overrides[module]
        if self.mode == 'all':
            return True
        if self.mode == 'none':
            return False
        if self.mode == 'matrix':
            return module == 'MATRIX_RAW'
        return module not in DEFAULT_HIDDEN

    def preset(self, mode):
        self.mode = mode
        self.overrides.clear()

    def visible(self, module, alarm):
        return self.enabled(module) or (alarm and self.always_errors)


def selftest():
    assert is_debug(dict(vendor_id=VID, product_id=PID, usage_page=USAGE_PAGE, usage=USAGE))
    assert not is_debug(dict(vendor_id=VID, product_id=PID, usage_page=1, usage=6))
    d = ReportDecoder()
    assert d.feed(b'[ALIVE] ok\n'.ljust(64, b'\x00')) == ['[ALIVE] ok']
    assert d.feed(b'\x00' * 65) == []

    def packet(seq, flags, data):
        return (MAGIC + bytes((1, flags)) + seq.to_bytes(2, 'little') +
                bytes((len(data), 0)) + data).ljust(64, b'\x00')

    long = b'[MATRIX_RAW] ' + b'A' * 43
    assert len(long) == 56
    assert d.feed(packet(65535, START, long)) == []
    assert d.feed(b'\x00' + packet(0, END, b' tail\n')) == [long.decode() + ' tail']
    assert d.feed(packet(1, START, long)) == []
    assert 'sequence gap' in d.feed(packet(3, END, b'tail'))[0]
    assert d.feed(packet(4, START | END | TRUNCATED, b'long')) == ['long [TRUNCATED]']
    assert d.feed(packet(5, START, long)) == []
    assert d.feed(packet(6, START | END, b'new')) == ['[HOST] WARN incomplete record discarded', 'new']
    for bad in (b'', bytes(29), packet(7, 8, b'x'), packet(7, START, b'x'), b'A' * 64):
        try:
            d.feed(bad)
        except ValueError:
            pass
        else:
            raise AssertionError('Malformed packet accepted')
    assert classify('[MATRIX_RAW] PRESS R2 S5') == ('MATRIX_RAW', False)
    assert classify('[00:00:02.001,000] <dbg> usbd_core: test') == ('USBD_CORE', False)
    assert classify('[00:00:02.001,000] <wrn> gpio_nrfx: test\nhexdump') == ('GPIO_NRFX', True)
    assert classify('[DEBUG] q=2 drop=0 sub=45 cb=45 rej=0') == ('DEBUG', False)
    assert classify('[USB_STATUS] fault=0') == ('USB_STATUS', False)
    assert classify('[DEBUG] q=2 drop=5') == ('DEBUG', True)
    assert classify('[MATRIX] FAULT rc=-5') == ('MATRIX', True)
    f = ModuleFilter()
    assert not f.visible('ALIVE', False) and f.visible('MATRIX_RAW', False)
    assert f.visible('MATRIX', True)
    f.preset('none'); assert not f.visible('NEW_MODULE', False)
    f.overrides['NEW_MODULE'] = True; assert f.visible('NEW_MODULE', False)
    f.always_errors = False; assert not f.visible('MATRIX', True)
    f.preset('matrix'); assert f.visible('MATRIX_RAW', False) and not f.visible('MATRIX', False)
    f.preset('all'); assert f.visible('ANY', False)
    print('[HID_CONSOLE_SELFTEST] PASS (framing, legacy, loss, module/severity filters)')


def run_gui():
    import hid
    import tkinter as tk
    from tkinter import ttk, scrolledtext, filedialog, messagebox

    class Console:
        def __init__(self, root):
            self.root = root
            root.title('nRF54LM20A USB HID Console v0.6')
            root.geometry('1400x760')
            self.devices, self.worker = [], None
            self.stop = threading.Event()
            self.events = queue.Queue(maxsize=2048)
            self.drops_lock = threading.Lock()
            self.dropped = self.total_dropped = self.evicted = 0
            self.closing = False
            self.history = deque(maxlen=HISTORY_MAX)
            self.counts = Counter()
            self.modules = set(MODULES)
            self.filters = ModuleFilter()
            top = ttk.Frame(root, padding=8)
            top.pack(fill=tk.X)
            self.combo = ttk.Combobox(top, state='readonly', width=70)
            self.combo.pack(side=tk.LEFT, fill=tk.X, expand=True, padx=4)
            for title, fn in [('Refresh', self.refresh), ('Connect', self.connect),
                              ('Disconnect', self.disconnect), ('Clear Log', self.clear),
                              ('Save All', lambda: self.save(False)), ('Save Visible', lambda: self.save(True))]:
                ttk.Button(top, text=title, command=fn).pack(side=tk.LEFT, padx=3)
            self.status = tk.StringVar(value='Disconnected')
            ttk.Label(root, textvariable=self.status, padding=6).pack(fill=tk.X)
            pane = ttk.Panedwindow(root, orient=tk.HORIZONTAL)
            pane.pack(fill=tk.BOTH, expand=True, padx=8, pady=4)
            side = ttk.Frame(pane, padding=5)
            main = ttk.Frame(pane)
            pane.add(side, weight=0)
            pane.add(main, weight=1)
            ttk.Label(side, text='Module filters (click Show)').pack(anchor='w')
            presets = ttk.Frame(side)
            presets.pack(fill=tk.X, pady=4)
            for label, mode in [('All', 'all'), ('None', 'none'), ('Matrix only', 'matrix'), ('Default', 'default')]:
                ttk.Button(presets, text=label, command=lambda m=mode: self.preset(m)).pack(side=tk.LEFT, padx=1)
            self.keep_errors = tk.BooleanVar(value=True)
            ttk.Checkbutton(side, text='Always show warnings / errors', variable=self.keep_errors,
                            command=self.apply_filter).pack(anchor='w')
            frame = ttk.Frame(side)
            frame.pack(fill=tk.BOTH, expand=True, pady=4)
            self.tree = ttk.Treeview(frame, columns=('show', 'count'), show='tree headings', selectmode='browse')
            self.tree.heading('#0', text='Module')
            self.tree.heading('show', text='Show')
            self.tree.heading('count', text='RX')
            self.tree.column('#0', width=165, stretch=True)
            self.tree.column('show', width=55, stretch=False, anchor='center')
            self.tree.column('count', width=70, stretch=False, anchor='e')
            scroll = ttk.Scrollbar(frame, orient=tk.VERTICAL, command=self.tree.yview)
            self.tree.configure(yscrollcommand=scroll.set)
            scroll.pack(side=tk.RIGHT, fill=tk.Y)
            self.tree.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
            self.tree.bind('<ButtonRelease-1>', self.toggle)
            self.tree.bind('<space>', self.toggle_selected)
            self.log = scrolledtext.ScrolledText(main, font=('Consolas', 11), bg='black', fg='white', wrap=tk.NONE)
            self.log.pack(fill=tk.BOTH, expand=True)
            self.log.tag_config('error', foreground='#FF9999')
            self.log.tag_config('matrix', foreground='#00FF66')
            self.totals = tk.StringVar()
            ttk.Label(root, textvariable=self.totals, padding=6).pack(fill=tk.X)
            self.update_modules()
            root.protocol('WM_DELETE_WINDOW', self.close)
            root.bind('<Control-l>', lambda _: self.clear())
            self.refresh()
            root.after(50, self.flush)

        def update_modules(self):
            for module in sorted(self.modules):
                values = ('[x]' if self.filters.enabled(module) else '[ ]', self.counts[module])
                if self.tree.exists(module):
                    self.tree.item(module, values=values)
                else:
                    self.tree.insert('', tk.END, iid=module, text=module, values=values)

        def toggle(self, event):
            if self.tree.identify_column(event.x) == '#1':
                module = self.tree.identify_row(event.y)
                if module:
                    self.filters.overrides[module] = not self.filters.enabled(module)
                    self.apply_filter()

        def toggle_selected(self, _):
            module = self.tree.focus()
            if module:
                self.filters.overrides[module] = not self.filters.enabled(module)
                self.apply_filter()
            return 'break'

        def preset(self, mode):
            self.filters.preset(mode)
            self.apply_filter()

        def apply_filter(self):
            self.filters.always_errors = self.keep_errors.get()
            self.update_modules()
            self.log.delete('1.0', tk.END)
            for item in self.history:
                self.display(item)
            self.log.see(tk.END)
            self.update_totals()

        def emit(self, text):
            stamp = datetime.datetime.now().strftime('%H:%M:%S.%f')[:-3]
            try:
                self.events.put_nowait((stamp, text))
            except queue.Full:
                with self.drops_lock:
                    self.dropped += 1

        def refresh(self):
            if self.worker is not None:
                return
            try:
                self.devices = [d for d in hid.enumerate(VID, PID) if is_debug(d)]
            except Exception as exc:
                self.devices = []
                self.emit(f'[HOST] ERROR enumeration: {exc}')
            self.combo['values'] = [f'[{i}] {d.get("product_string")} | FF00:0001 | IF {d.get("interface_number")}'
                                    for i, d in enumerate(self.devices)]
            self.combo.set('')
            if self.devices:
                self.combo.current(0)
            self.status.set(f'{len(self.devices)} debug interface(s); disconnected')

        def connect(self):
            if self.worker is not None:
                return
            index = self.combo.current()
            if not 0 <= index < len(self.devices):
                self.emit('[HOST] WARN no debug HID selected; refresh first')
                return
            self.stop.clear()
            self.worker = threading.Thread(target=self.read_loop, args=(self.devices[index]['path'],), daemon=True)
            self.status.set('Connecting / receiving')
            self.worker.start()

        def read_loop(self, path):
            dev = None
            decoder = ReportDecoder()
            try:
                dev = hid.device()
                dev.open_path(path)
                self.emit('[HOST] Debug HID connected (195D:9000 FF00:0001)')
                while not self.stop.is_set():
                    data = dev.read(REPORT_LEN + 1, 100)
                    if data:
                        try:
                            for text in decoder.feed(data):
                                self.emit(text)
                        except ValueError as exc:
                            self.emit(f'[HOST] ERROR {exc}')
            except Exception as exc:
                self.emit(f'[HOST] ERROR HID: {exc}')
            finally:
                if dev is not None:
                    try:
                        dev.close()
                    except Exception:
                        pass
                self.emit('[HOST] Debug HID disconnected')

        def disconnect(self):
            if self.worker is not None:
                self.stop.set()
                self.status.set('Disconnecting')

        def clear(self):
            self.log.delete('1.0', tk.END)
            self.history.clear()
            self.counts.clear()
            self.evicted = self.total_dropped = 0
            with self.drops_lock:
                self.dropped = 0
            while True:
                try:
                    self.events.get_nowait()
                except queue.Empty:
                    break
            self.update_modules()
            self.update_totals()

        def display(self, item):
            module, alarm, line = item
            if self.filters.visible(module, alarm):
                self.log.insert(tk.END, line, 'error' if alarm else 'matrix' if module == 'MATRIX_RAW' else '')

        def retain(self, stamp, text):
            module, alarm = classify(text)
            self.modules.add(module)
            self.counts[module] += 1
            if len(self.history) == HISTORY_MAX:
                old_module, old_alarm, old_line = self.history.popleft()
                self.evicted += 1
                if self.filters.visible(old_module, old_alarm):
                    self.log.delete('1.0', f'{old_line.count(chr(10)) + 1}.0')
            item = (module, alarm, f'[{stamp}] {text.rstrip()}\n')
            self.history.append(item)
            self.display(item)

        def update_totals(self):
            visible = sum(self.filters.visible(m, a) for m, a, _ in self.history)
            self.totals.set(f'RX={sum(self.counts.values())}  retained={len(self.history)}  visible={visible}  '
                            f'hidden={len(self.history)-visible}  host queue lost={self.total_dropped}  history evicted={self.evicted}')

        def save(self, visible_only):
            filename = filedialog.asksaveasfilename(defaultextension='.txt', filetypes=[('Text log', '*.txt')])
            if filename:
                try:
                    with open(filename, 'w', encoding='utf-8') as file:
                        for module, alarm, line in self.history:
                            if not visible_only or self.filters.visible(module, alarm):
                                file.write(line)
                except OSError as exc:
                    messagebox.showerror('Save failed', str(exc))

        def flush(self):
            auto_scroll = self.log.yview()[1] >= 0.99
            changed = False
            for _ in range(256):
                try:
                    stamp, text = self.events.get_nowait()
                except queue.Empty:
                    break
                self.retain(stamp, text)
                changed = True
            with self.drops_lock:
                drops, self.dropped = self.dropped, 0
            if drops:
                self.total_dropped += drops
                self.retain(datetime.datetime.now().strftime('%H:%M:%S.%f')[:-3], f'[HOST] WARN UI queue lost {drops} records')
                changed = True
            if changed:
                self.update_modules()
                self.update_totals()
                if auto_scroll:
                    self.log.see(tk.END)
            if self.worker is not None and not self.worker.is_alive():
                self.worker = None
                self.status.set('Disconnected')
            if self.closing and self.worker is None:
                self.root.destroy()
                return
            self.root.after(50, self.flush)

        def close(self):
            self.closing = True
            self.disconnect()

    root = tk.Tk()
    Console(root)
    root.mainloop()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--self-test', action='store_true')
    args = parser.parse_args()
    if args.self_test:
        selftest()
    else:
        run_gui()
