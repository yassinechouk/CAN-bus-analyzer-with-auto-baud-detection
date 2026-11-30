"""Message catalogue of the simulated car network (a tiny DBC in Python).

Shared by the ECU simulator on the Pi and by the dashboard on the PC, so both decode frames the
same way. Every application frame is 8 bytes; byte 7 is an alive counter (+1 per frame), which
makes each frame unique and lets the dashboard match analyzer frames against the bus truth.
"""
import struct

EMS = 0x0C0      # engine
ABS = 0x1A0      # brakes / wheel speed
TCU = 0x1F0      # gearbox
BCM = 0x3B0      # body: ignition, doors, driver pedals
IPC = 0x420      # instrument cluster
NM_BASE = 0x500  # network management: 0x500 + node number
BABBLE = 0x050   # babbling-idiot fault (high priority id)
LOAD_BASE = 0x600  # background load: 0x600..0x60F

NODES = {"EMS": 1, "ABS": 2, "TCU": 3, "BCM": 4, "IPC": 5}

# Cluster warning lamps (IPC byte 0).
WARN_ENGINE = 0x01  # engine ECU missing
WARN_ABS = 0x02     # ABS ECU missing
WARN_TCU = 0x04     # gearbox ECU missing
WARN_DOOR = 0x08    # door open while moving
WARN_RPM = 0x10     # implausible engine speed

# id: (name, sender, period in s, values [(signal, byte, struct fmt, scale, offset)],
#      bits [(signal, byte, bit)])
SPEC = {
    EMS: ("EMS_Engine", "EMS", 0.010,
          [("rpm", 0, "H", 1, 0), ("throttle", 2, "B", 1, 0), ("coolant", 3, "B", 1, -40),
           ("torque", 5, "B", 1, 0)],
          [("running", 4, 0), ("torque_red", 4, 1), ("limp", 4, 2)]),
    ABS: ("ABS_Speed", "ABS", 0.020,
          [("speed", 0, "H", 0.01, 0), ("brake", 2, "B", 1, 0)],
          [("abs_active", 3, 0), ("brake_lamp", 3, 1)]),
    TCU: ("TCU_Gear", "TCU", 0.050,
          [("gear", 0, "B", 1, 0)],
          [("limp", 1, 0)]),
    BCM: ("BCM_Body", "BCM", 0.100,
          [("ignition", 0, "B", 1, 0), ("doors", 1, "B", 1, 0), ("brake_pedal", 2, "B", 1, 0),
           ("throttle_pedal", 3, "B", 1, 0)],
          [("chime", 4, 0)]),
    IPC: ("IPC_Cluster", "IPC", 0.200,
          [("warnings", 0, "B", 1, 0), ("speed", 1, "H", 1, 0)],
          []),
}
NM_PERIOD = 0.500
NM_SPEC = ([("node", 0, "B", 1, 0)], [("request", 1, 0)])

_MAX = {"B": 0xFF, "H": 0xFFFF}


def _layout(can_id):
    if can_id in SPEC:
        return SPEC[can_id][3], SPEC[can_id][4]
    if NM_BASE < can_id <= NM_BASE + 0x3F:
        return NM_SPEC
    return None


def encode(can_id, values, alive):
    """Build the 8 data bytes of a frame from physical values (missing signals = 0)."""
    data = bytearray(8)
    layout = _layout(can_id)
    if layout is None:
        raise KeyError(hex(can_id))
    for name, pos, fmt, scale, offset in layout[0]:
        raw = int(round((values.get(name, offset) - offset) / scale))
        struct.pack_into("<" + fmt, data, pos, max(0, min(_MAX[fmt], raw)))
    for name, pos, bit in layout[1]:
        if values.get(name):
            data[pos] |= 1 << bit
    data[7] = alive & 0xFF
    return bytes(data)


def decode(can_id, data):
    """Return (message name, sender, {signal: value}); ("UNKNOWN", None, {}) if not ours."""
    data = bytes(data).ljust(8, b"\0")
    if BABBLE == can_id:
        return "BABBLE", None, {"counter": struct.unpack_from("<I", data, 0)[0]}
    if LOAD_BASE <= can_id < LOAD_BASE + 16:
        return "LOAD", None, {"counter": struct.unpack_from("<I", data, 0)[0]}
    layout = _layout(can_id)
    if layout is None:
        return "UNKNOWN", None, {}
    values = {}
    for name, pos, fmt, scale, offset in layout[0]:
        raw = struct.unpack_from("<" + fmt, data, pos)[0]
        values[name] = raw * scale + offset if scale != 1 else raw + offset
    for name, pos, bit in layout[1]:
        values[name] = (data[pos] >> bit) & 1
    values["alive"] = data[7]
    if can_id in SPEC:
        return SPEC[can_id][0], SPEC[can_id][1], values
    sender = next((n for n, k in NODES.items() if k == can_id - NM_BASE), None)
    return "NM", sender, values


def counter_frame(counter):
    """Data of a load or babble frame: a 32-bit counter, so each frame is unique."""
    return struct.pack("<I", counter & 0xFFFFFFFF) + bytes(4)
