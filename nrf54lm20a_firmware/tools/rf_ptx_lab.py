"""Explicit JP_WIRELESS PTX engineering control via USB RawHID.
Run alongside the Dongle Test App v0.1.48 (do not open keyboard controls concurrently).
"""
import argparse
import struct
import time

VID, PID, PAGE, USAGE = 0x195D, 0x9000, 0xFF60, 0x61
STATES = ("Idle", "Queued", "Running", "Done", "Stopped", "Error")


def decode(data):
    if len(data) == 33 and data[0] == 0:
        data = data[1:]
    if len(data) != 32 or data[:4] != b"PTS1":
        raise RuntimeError("No valid PTX lab reply; check engineering firmware.")
    state, allowed, channel, phy, sent, ack, fail, attempts, rc, cmd_rc = struct.unpack(
        "<4B4I2i", data[4:])
    if state >= len(STATES) or allowed > 1 or ack + fail > sent:
        raise RuntimeError("Invalid PTX statistics.")
    return dict(state=state, allowed=allowed, channel=channel, phy=phy,
                sent=sent, ack=ack, fail=fail, attempts=attempts, rc=rc, cmd_rc=cmd_rc)


def query(device, command=0):
    req = b"\0RPT1" + bytes([command]) + bytes(27)
    if device.write(req) != len(req):
        raise RuntimeError("Incomplete HID request")
    return decode(bytes(device.read(33, 1500)))


def show(s):
    print(f"{STATES[s['state']]} allowed={s['allowed']} "
          f"ch={s['channel']} PHY={s['phy']} Mbps submitted={s['sent']} "
          f"ACK={s['ack']} failed={s['fail']} attempts_raw_sum={s['attempts']} "
          f"rc={s['rc']} cmd_rc={s['cmd_rc']}", flush=True)


def run(command):
    import hid
    entries = [x for x in hid.enumerate(VID, PID)
               if (x.get("usage_page"), x.get("usage")) == (PAGE, USAGE)]
    if len(entries) != 1:
        raise RuntimeError(f"Connect exactly one JP_WIRELESS RawHID 195D:9000; found {len(entries)}")
    dev = hid.device()
    dev.open_path(entries[0]["path"])
    started = False
    try:
        if command == "status":
            show(query(dev))
            return 0
        if command == "stop":
            show(query(dev, 2))
            return 0
        # Keep one handle open throughout and renew device-side lease.
        s = query(dev, 1)
        show(s)
        if s["cmd_rc"]:
            return 1
        started = True
        deadline = time.monotonic() + 24
        while s["state"] in (1, 2) and time.monotonic() < deadline:
            time.sleep(0.5)
            s = query(dev)
            show(s)
        if s["state"] == 3 and s["rc"] == 0:
            started = False
            print("TX loop complete; compare ACK and Dongle accepted-unique counts.")
            return 0
        return 1
    finally:
        if started:
            try:
                show(query(dev, 2))
            except Exception:
                print("Stop reply unavailable; firmware lease will expire.")
        dev.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("command", choices=("start", "status", "stop"))
    args = parser.parse_args()
    try:
        raise SystemExit(run(args.command))
    except KeyboardInterrupt:
        raise SystemExit(130)
