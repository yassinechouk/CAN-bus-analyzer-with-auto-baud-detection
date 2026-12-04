"""The bit rate the CAN chip really runs, and the range a user may ask for.

The MCP2515 on the HAT runs its CAN logic at 6 MHz (12 MHz crystal / 2) with 6 to 25 time
quanta per bit, so it cannot make every rate: Linux picks the nearest timing it can. The rate
really applied is read back from `ip -details -json link show can0`.
"""
import json

# What the bench supports end to end: the Pi makes 3750..1000000 bit/s, the analyzer measures
# 5000..1050000 bit/s, and CAN itself stops at 1 Mbit/s.
RATE_MIN = 5000
RATE_MAX = 1000000


def actual_bitrate(ip_json_text):
    """Bit rate from `ip -details -json link show <if>` output, or None (down, not CAN, bad text)."""
    try:
        return int(json.loads(ip_json_text)[0]["linkinfo"]["info_data"]["bittiming"]["bitrate"])
    except (ValueError, KeyError, IndexError, TypeError):
        return None


def check_rate(rate):
    """None if the rate may be requested (0 = bus off), else the reason in plain words."""
    if rate == 0 or RATE_MIN <= rate <= RATE_MAX:
        return None
    return f"{rate} bit/s is outside the allowed range, 5 000 to 1 000 000 bit/s"
