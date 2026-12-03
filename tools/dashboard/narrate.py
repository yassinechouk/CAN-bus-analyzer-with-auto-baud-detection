"""Plain-language texts for the dashboard's "What happened" list."""
import re

ECU_NAMES = {"EMS": "engine", "ABS": "brakes", "TCU": "gearbox", "BCM": "body", "IPC": "cluster"}
SWITCHES = {"ignition": "Ignition", "auto": "Automatic drive"}


def rate_text(rate):
    if rate >= 1000000:
        return f"{rate / 1e6:g} Mbit/s"
    return f"{round(rate / 1000, 1):g} kbit/s"


def command_text(cmd):
    """What the user just did, or None for continuous controls (pedals, sliders) and unknown input."""
    c = cmd.get("cmd")
    try:
        if c == "bitrate":
            rate = int(cmd["value"])
            return f"You set the bus to {rate_text(rate)}" if rate else "You switched the bus off"
        if c == "fault":
            on = bool(cmd.get("on"))
            if cmd.get("kind") == "silent":
                return f"You {'killed' if on else 'revived'} the {ECU_NAMES.get(cmd.get('ecu'), cmd.get('ecu'))} ECU"
            if cmd.get("kind") == "babble":
                return "A babbling node floods the bus" if on else "The babbling node is quiet again"
            if cmd.get("kind") == "corrupt":
                return "The engine now reports 9000 rpm" if on else "The engine reports its real rpm again"
        if c == "input" and cmd.get("key") in SWITCHES:
            return f"{SWITCHES[cmd['key']]} {'on' if int(cmd['value']) else 'off'}"
    except (KeyError, ValueError, TypeError):
        return None
    return None


def pi_log_text(msg):
    """A Pi message without its diagnostic details."""
    m = re.match(r"bus at (\d+) bit/s", msg)
    if m:
        return f"Pi: bus now at {rate_text(int(m.group(1)))}"
    return f"Pi: {msg}"
