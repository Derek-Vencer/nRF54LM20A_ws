"""Strict decoder for firmware-reported RFS1 RF telemetry (not simulated data)."""
import struct

SIZE = 32
CHANNEL_VALID, ACTIVE, AUTHENTICATED, RSSI_VALID, COUNTERS_VALID = (1, 2, 4, 8, 16)
FLAGS = 0x1f
CH_MIN, CH_MAX = 2, 80
AGE_UNKNOWN = 0xffffffff

def decode_rf_status(data):
    if len(data) != SIZE or data[:4] != b'RFS1':
        raise ValueError("Invalid RFS1 response")
    flags, ch, mhz, rssi, phy, reserved, tx, rx, ack, retry, age = struct.unpack_from(
        "<BBHbBHIIIII", data, 4)
    configured = bool(flags & CHANNEL_VALID)
    active = bool(flags & ACTIVE)
    authenticated = bool(flags & AUTHENTICATED)
    rssi_valid = bool(flags & RSSI_VALID)
    counters_valid = bool(flags & COUNTERS_VALID)
    if flags & ~FLAGS or reserved:
        raise ValueError("Unknown RF status flags/reserved bits")
    if configured:
        if not CH_MIN <= ch <= CH_MAX or mhz != 2400 + ch or phy != 2:
            raise ValueError("Inconsistent RF channel/frequency/PHY")
    elif (ch, mhz, phy) != (255, 0, 0):
        raise ValueError("Unconfigured RF fields must be unknown")
    if active and not configured or authenticated and not active:
        raise ValueError("Invalid RF activity/authentication state")
    if rssi_valid:
        if not active or not -127 <= rssi <= 0 or age == AGE_UNKNOWN:
            raise ValueError("Invalid RF RSSI")
    elif rssi != 0 or age != AGE_UNKNOWN:
        raise ValueError("Invalid unavailable RSSI fields")
    if not counters_valid and any((tx, rx, ack, retry)):
        raise ValueError("Unexpected counters")
    return {
        "configured": configured, "active": active, "authenticated": authenticated,
        "channel": ch if configured else None,
        "frequency_mhz": mhz if configured else None,
        "phy_mbps": phy if configured else None,
        "rssi_dbm": rssi if rssi_valid else None,
        "rx_age_ms": age if rssi_valid else None,
        "tx": tx if counters_valid else None, "rx": rx if counters_valid else None,
        "ack": ack if counters_valid else None, "retry": retry if counters_valid else None,
    }

def channel_text(status):
    if status["channel"] is None:
        return "RF Channel -- | Frequency --"
    state = "Active" if status["active"] else "Configured, radio inactive"
    return f"RF Channel {status['channel']} | {status['frequency_mhz']} MHz | {state}"
