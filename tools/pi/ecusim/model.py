"""ECU network model: five ECUs that talk only through CAN frames, plus driver, load and faults.

Pure logic, no sockets: tick(t) returns the frames the ECUs want to send, on_bus(id, data, t)
delivers a frame that really went on the bus (the echo on the Pi). An ECU therefore reacts only
to what was transmitted, like a real one: if nobody acknowledges, nobody hears anything.

Network management (simplified AUTOSAR NM): an ECU that needs the bus sends NM frames with the
request bit; an NM request wakes the others up; with no request on the bus for READY_SLEEP the
ECUs stop sending (sleep), and the bus goes quiet.
"""
from . import messages as m

READY_SLEEP = 2.0    # s without any bus request before sleeping
LOST_AFTER = 0.5     # s without a frame before a partner counts as missing
IGNITION_AGE = 1.0   # s: the last BCM frame tells the ignition state for this long


class Ecu:
    def __init__(self, name, net):
        self.name = name
        self.node = m.NODES[name]
        self.net = net
        self.can_id = next(i for i, s in m.SPEC.items() if s[1] == name)
        self.period = m.SPEC[self.can_id][2]
        self.awake = False
        self.silent = False          # fault: the ECU is dead
        self.alive = 0
        self.nm_alive = 0
        self.next_app = 0.0
        self.next_nm = 0.0
        self.rx = {}                 # id -> (time, values) of the last frame heard
        self.nm_wake = False         # an NM request was heard while asleep
        self.last_request_seen = -1e9
        self.last_own_request = -1e9
        self.awake_since = 0.0
        self.last_t = None
        self.values = {}

    # ---- what the ECU heard on the bus ----
    def receive(self, can_id, values, t):
        self.rx[can_id] = (t, values)
        if m.NM_BASE < can_id <= m.NM_BASE + 0x3F and values.get("request"):
            self.last_request_seen = t
            if not self.awake:
                self.nm_wake = True

    def fresh(self, can_id, t, max_age=LOST_AFTER):
        r = self.rx.get(can_id)
        return r[1] if r is not None and t - r[0] <= max_age else None

    def lost(self, can_id, t):
        """A partner is missing: we are up for a while and heard nothing from it lately."""
        return self.awake and t - self.awake_since > LOST_AFTER and self.fresh(can_id, t) is None

    def ignition(self, t):
        bcm = self.fresh(m.BCM, t, IGNITION_AGE)
        return bool(bcm and bcm["ignition"])

    # ---- behaviour, overridden per ECU ----
    def requests_bus(self, t):
        return self.ignition(t)

    def app_active(self, t):
        return self.ignition(t)

    def update(self, t, dt):
        """Compute self.values (the signals of the ECU's own message)."""

    # ---- scheduler ----
    def tick(self, t):
        dt = 0.0 if self.last_t is None else t - self.last_t
        self.last_t = t
        req = self.requests_bus(t)
        if req:
            self.last_own_request = t
        if not self.awake and (req or self.nm_wake):
            self.awake = True
            self.awake_since = t
            self.next_nm = t
            self.next_app = t
        self.nm_wake = False
        if self.awake and t - max(self.last_own_request, self.last_request_seen, self.awake_since) > READY_SLEEP:
            self.awake = False

        self.update(t, dt)
        frames = []
        if not self.awake or self.silent:
            return frames
        if req and t >= self.next_nm:
            frames.append((m.NM_BASE + self.node,
                           m.encode(m.NM_BASE + self.node, {"node": self.node, "request": 1}, self.nm_alive)))
            self.nm_alive += 1
            self.next_nm = _next(self.next_nm, t, m.NM_PERIOD)
        if self.app_active(t) and t >= self.next_app:
            frames.append((self.can_id, m.encode(self.can_id, self.values, self.alive)))
            self.alive += 1
            self.next_app = _next(self.next_app, t, self.period)
        return frames


def _next(deadline, t, period):
    """Keep a fixed period; if far behind (was inactive), restart from now."""
    deadline += period
    return deadline if deadline > t - period else t + period


class Engine(Ecu):
    def __init__(self, name, net):
        super().__init__(name, net)
        self.rpm = 0.0
        self.coolant = 20.0
        self.corrupt = False

    def update(self, t, dt):
        bcm = self.fresh(m.BCM, t, IGNITION_AGE)
        ign = bool(bcm and bcm["ignition"])
        throttle = bcm["throttle_pedal"] if ign else 0
        abs_msg = self.fresh(m.ABS, t)
        abs_active = bool(abs_msg and abs_msg["abs_active"])
        limp = ign and self.lost(m.TCU, t)     # no gearbox: protect the driveline
        target = 800 + throttle * 55 if ign else 0
        if limp:
            target = min(target, 2500)
        self.rpm += (target - self.rpm) * min(1.0, 3.0 * dt)
        self.coolant = min(90.0, self.coolant + 2.0 * dt) if ign else max(20.0, self.coolant - 0.2 * dt)
        torque = throttle * (0.3 if abs_active else 1.0) if ign else 0
        self.values = {"rpm": 9000 if self.corrupt else int(self.rpm), "throttle": throttle,
                       "coolant": int(self.coolant), "torque": int(torque), "running": int(ign),
                       "torque_red": int(abs_active), "limp": int(limp)}


class Brakes(Ecu):
    def __init__(self, name, net):
        super().__init__(name, net)
        self.speed = 0.0

    def update(self, t, dt):
        ems = self.fresh(m.EMS, t)
        torque = ems["torque"] if ems else 0
        bcm = self.fresh(m.BCM, t, IGNITION_AGE)
        brake = bcm["brake_pedal"] if bcm else 0
        accel = torque * 0.1 - brake * 0.12 - 0.04 * self.speed - (0.5 if self.speed > 0 else 0.0)
        self.speed = max(0.0, self.speed + accel * dt)
        self.values = {"speed": round(self.speed, 2), "brake": brake,
                       "abs_active": int(brake > 80 and self.speed > 10), "brake_lamp": int(brake > 0)}


class Gearbox(Ecu):
    GEARS = ((15, 1), (30, 2), (50, 3), (70, 4), (90, 5))

    def update(self, t, dt):
        ign = self.ignition(t)
        abs_msg = self.fresh(m.ABS, t)
        limp = ign and self.lost(m.ABS, t)
        if not ign:
            gear = 0
        elif limp or abs_msg is None:
            gear = 3                            # no speed: hold a safe middle gear
        else:
            gear = next((g for limit, g in self.GEARS if abs_msg["speed"] < limit), 6)
        self.values = {"gear": gear, "limp": int(limp)}


class Body(Ecu):
    def __init__(self, name, net):
        super().__init__(name, net)
        self.last_door_change = -1e9
        self.doors = 0

    def requests_bus(self, t):
        return bool(self.net.inputs["ignition"]) or t - self.last_door_change < 5.0

    def app_active(self, t):
        return True  # the body controller reports the driver inputs whenever it is awake

    def update(self, t, dt):
        inp = self.net.inputs
        if inp["doors"] != self.doors:
            self.doors = inp["doors"]
            self.last_door_change = t
        abs_msg = self.fresh(m.ABS, t)
        moving = bool(abs_msg and abs_msg["speed"] > 5)
        self.values = {"ignition": inp["ignition"], "doors": inp["doors"], "brake_pedal": inp["brake"],
                       "throttle_pedal": inp["throttle"], "chime": int(bool(inp["doors"]) and moving)}


class Cluster(Ecu):
    def update(self, t, dt):
        ign = self.ignition(t)
        warn = 0
        if ign:
            warn |= m.WARN_ENGINE if self.lost(m.EMS, t) else 0
            warn |= m.WARN_ABS if self.lost(m.ABS, t) else 0
            warn |= m.WARN_TCU if self.lost(m.TCU, t) else 0
        bcm = self.fresh(m.BCM, t)
        warn |= m.WARN_DOOR if bcm and bcm["chime"] else 0
        ems = self.fresh(m.EMS, t)
        warn |= m.WARN_RPM if ems and ems["rpm"] > 7000 else 0
        abs_msg = self.fresh(m.ABS, t)
        self.values = {"warnings": warn, "speed": int(abs_msg["speed"]) if abs_msg else 0}


class AutoDriver:
    """Drive cycle: idle, accelerate, cruise, brake to a stop, idle again."""
    PHASES = (("idle", 3.0, 0, 0), ("accelerate", 8.0, 45, 0), ("cruise", 6.0, 20, 0),
              ("brake", None, 0, 60), ("stopped", 3.0, 0, 0))

    def __init__(self):
        self.phase = 0
        self.phase_start = None

    def drive(self, t, speed):
        if self.phase_start is None:
            self.phase_start = t
        name, duration, throttle, brake = self.PHASES[self.phase]
        done = speed < 1.0 if duration is None else t - self.phase_start >= duration
        if done:
            self.phase = (self.phase + 1) % len(self.PHASES)
            self.phase_start = t
            name, duration, throttle, brake = self.PHASES[self.phase]
        return name, throttle, brake

    def reset(self):
        self.phase = 0
        self.phase_start = None


class Network:
    INPUTS = ("ignition", "doors", "throttle", "brake", "auto", "load_fps")

    def __init__(self):
        self.inputs = {k: 0 for k in self.INPUTS}
        self.ecus = {"EMS": Engine("EMS", self), "ABS": Brakes("ABS", self), "TCU": Gearbox("TCU", self),
                     "BCM": Body("BCM", self), "IPC": Cluster("IPC", self)}
        self.babble = False
        self.driver = AutoDriver()
        self.driver_phase = "manual"
        self.load_acc = 0.0
        self.load_counter = 0
        self.babble_counter = 0
        self.last_t = None

    def set_input(self, key, value):
        if key not in self.INPUTS:
            raise KeyError(key)
        limits = {"ignition": 1, "doors": 0x0F, "throttle": 100, "brake": 100, "auto": 1, "load_fps": 3000}
        self.inputs[key] = max(0, min(limits[key], int(value)))
        if key == "auto" and not self.inputs["auto"]:
            self.driver.reset()
            self.inputs["throttle"] = self.inputs["brake"] = 0

    def set_fault(self, kind, ecu, on):
        if kind == "silent":
            self.ecus[ecu].silent = bool(on)
        elif kind == "corrupt":
            self.ecus["EMS"].corrupt = bool(on)
        elif kind == "babble":
            self.babble = bool(on)
        else:
            raise KeyError(kind)

    def tick(self, t):
        dt = 0.0 if self.last_t is None else t - self.last_t
        self.last_t = t
        if self.inputs["auto"] and self.inputs["ignition"]:
            self.driver_phase, thr, brk = self.driver.drive(t, self.ecus["ABS"].speed)
            self.inputs["throttle"], self.inputs["brake"] = thr, brk
        else:
            self.driver_phase = "manual"
        frames = []
        for ecu in self.ecus.values():
            frames += ecu.tick(t)
        self.load_acc += self.inputs["load_fps"] * dt
        while self.load_acc >= 1.0:
            self.load_acc -= 1.0
            frames.append((m.LOAD_BASE + self.load_counter % 16, m.counter_frame(self.load_counter)))
            self.load_counter += 1
        if self.babble:
            for _ in range(20):  # far more than the bus can take: it saturates the TX queue
                frames.append((m.BABBLE, m.counter_frame(self.babble_counter)))
                self.babble_counter += 1
        return frames

    def on_bus(self, can_id, data, t):
        name, sender, values = m.decode(can_id, data)
        if name in ("UNKNOWN", "LOAD", "BABBLE"):
            return
        for ecu in self.ecus.values():
            if ecu.name != sender:
                ecu.receive(can_id, values, t)

    def snapshot(self):
        ecus = {}
        for name, e in self.ecus.items():
            v = dict(e.values)
            v.update({"awake": e.awake, "silent": e.silent})
            if name == "EMS":
                v["corrupt"] = e.corrupt
                v.setdefault("rpm", 0)
            ecus[name] = v
        return {"inputs": dict(self.inputs), "babble": self.babble, "driver_phase": self.driver_phase,
                "ecus": ecus}
