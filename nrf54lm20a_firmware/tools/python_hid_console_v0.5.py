#!/usr/bin/env python3
"""nRF54LM20A HID console v0.5; read-only, no keyboard collection access."""
import argparse
import datetime
import queue
import threading

VID, PID = 0x195D, 0x9000
USAGE_PAGE, USAGE = 0xFF00, 0x01
REPORT_LEN = 64


def is_debug(info):
    return (info.get('vendor_id'), info.get('product_id'),
            info.get('usage_page'), info.get('usage')) == (VID, PID, USAGE_PAGE, USAGE)


def decode_report(data):
    raw = bytes(data)
    if len(raw) == REPORT_LEN + 1 and raw[0] == 0:
        raw = raw[1:]
    if len(raw) != REPORT_LEN:
        raise ValueError(f'Unexpected report length: {len(raw)}')
    raw = raw.rstrip(b'\x00')
    if not raw:
        return ''
    if not raw.endswith(b'\n') or any(b < 32 or b > 126 for b in raw[:-1]):
        raise ValueError('Invalid debug text report: ' + raw.hex(' '))
    return raw.decode('ascii')


def selftest():
    msg = b'[BOOT] nRF54LM20A\n'
    report = msg.ljust(REPORT_LEN, b'\x00')
    assert decode_report(report) == msg.decode()
    assert decode_report(b'\x00' + report) == msg.decode()
    assert decode_report(bytes(REPORT_LEN)) == ''
    assert decode_report(b'A' * 63 + b'\n') == 'A' * 63 + '\n'
    assert is_debug(dict(vendor_id=VID, product_id=PID, usage_page=USAGE_PAGE, usage=USAGE))
    assert not is_debug(dict(vendor_id=VID, product_id=PID, usage_page=1, usage=6))
    for bad in (b'', bytes(29), b'\x01' + report, b'A' * 64,
                b'A\x00B\n'.ljust(64, b'\x00')):
        try:
            decode_report(bad)
        except ValueError:
            pass
        else:
            raise AssertionError('Malformed report accepted')
    print('[HID_CONSOLE_SELFTEST] PASS (decoder and device filter only)')


def run_gui():
    import hid
    import tkinter as tk
    from tkinter import ttk, scrolledtext, filedialog, messagebox

    class Console:
        def __init__(self, root):
            self.root = root
            root.title('nRF54LM20A USB HID Console v0.5')
            root.geometry('1200x650')
            self.devices = []
            self.worker = None
            self.stop = threading.Event()
            self.events = queue.Queue(maxsize=1024)
            self.dropped = 0
            self.drops_lock = threading.Lock()
            self.closing = False
            top = ttk.Frame(root, padding=8)
            top.pack(fill=tk.X)
            self.combo = ttk.Combobox(top, state='readonly', width=70)
            self.combo.pack(side=tk.LEFT, fill=tk.X, expand=True, padx=4)
            for title, fn in [('Refresh', self.refresh), ('Connect', self.connect),
                              ('Disconnect', self.disconnect), ('Clear Log', self.clear),
                              ('Save Log', self.save)]:
                ttk.Button(top, text=title, command=fn).pack(side=tk.LEFT, padx=3)
            self.status = tk.StringVar(value='Disconnected')
            ttk.Label(root, textvariable=self.status, padding=8).pack(fill=tk.X)
            self.log = scrolledtext.ScrolledText(root, font=('Consolas', 11),
                                                bg='black', fg='white', wrap=tk.NONE)
            self.log.pack(fill=tk.BOTH, expand=True, padx=8, pady=8)
            self.log.tag_config('error', foreground='#FF9999')
            self.log.tag_config('info', foreground='#00FF66')
            root.protocol('WM_DELETE_WINDOW', self.close)
            root.bind('<Control-l>', lambda _: self.clear())
            self.refresh()
            root.after(50, self.flush)

        def emit(self, line, tag=''):
            stamp = datetime.datetime.now().strftime('%H:%M:%S.%f')[:-3]
            try:
                self.events.put_nowait((f'[{stamp}] {line.rstrip()}\n', tag))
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
                self.emit(f'Enumeration failed: {exc}', 'error')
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
                self.emit('No debug HID selected; refresh after plugging in.', 'error')
                return
            info = self.devices[index]
            self.stop.clear()
            self.worker = threading.Thread(target=self.read_loop, args=(info['path'],), daemon=True)
            self.status.set('Connecting / receiving')
            self.worker.start()

        def read_loop(self, path):
            dev = None
            try:
                dev = hid.device()
                dev.open_path(path)
                self.emit('Debug HID connected (195D:9000 FF00:0001)', 'info')
                while not self.stop.is_set():
                    data = dev.read(REPORT_LEN + 1, 100)
                    if data:
                        try:
                            line = decode_report(data)
                            if line:
                                self.emit(line)
                        except ValueError as exc:
                            self.emit(str(exc), 'error')
            except Exception as exc:
                self.emit(f'HID error: {exc}', 'error')
            finally:
                if dev is not None:
                    try:
                        dev.close()
                    except Exception:
                        pass
                self.emit('Debug HID disconnected', 'info')

        def disconnect(self):
            if self.worker is not None:
                self.stop.set()
                self.status.set('Disconnecting')

        def clear(self):
            self.log.delete('1.0', tk.END)
            while True:
                try:
                    self.events.get_nowait()
                except queue.Empty:
                    break

        def save(self):
            filename = filedialog.asksaveasfilename(defaultextension='.txt',
                                                     filetypes=[('Text log', '*.txt')])
            if filename:
                try:
                    with open(filename, 'w', encoding='utf-8') as file:
                        file.write(self.log.get('1.0', 'end-1c'))
                except OSError as exc:
                    messagebox.showerror('Save failed', str(exc))

        def flush(self):
            auto_scroll = self.log.yview()[1] >= 0.99
            for _ in range(256):
                try:
                    line, tag = self.events.get_nowait()
                except queue.Empty:
                    break
                self.log.insert(tk.END, line, tag)
            with self.drops_lock:
                drops, self.dropped = self.dropped, 0
            if drops:
                self.log.insert(tk.END, f'[HOST] UI queue dropped {drops} lines\n', 'error')
            lines = int(self.log.index('end-1c').split('.')[0])
            if lines > 10001:
                self.log.delete('1.0', f'{lines - 10000}.0')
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
