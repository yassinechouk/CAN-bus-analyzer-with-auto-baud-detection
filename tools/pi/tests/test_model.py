"""Unit tests for the ECU network model (no CAN hardware).

Run from tools/pi:  python -m unittest discover -s tests -v
The harness plays the bus: every frame an ECU emits is delivered back to the network at once,
as the echo of a transmitted frame would be on the Pi.
"""
import unittest

from ecusim import messages as m
from ecusim.model import Network

DT = 0.005  # 5 ms tick


class Bench:
    """Runs the network with an ideal bus (every frame transmitted and echoed)."""

    def __init__(self, bus_ok=True):
        self.net = Network()
        self.t = 0.0
        self.bus_ok = bus_ok
        self.sent = []  # (t, id, data)

    def run(self, seconds):
        end = self.t + seconds
        while self.t < end:
            self.t += DT
            for can_id, data in self.net.tick(self.t):
                self.sent.append((self.t, can_id, data))
                if self.bus_ok:
                    self.net.on_bus(can_id, data, self.t)

    def ids_between(self, t0, t1):
        return {i for (t, i, _) in self.sent if t0 <= t < t1}

    def last(self, can_id):
        for t, i, d in reversed(self.sent):
            if i == can_id:
                return m.decode(i, d)[2]
        return None


class MessagesTest(unittest.TestCase):
    def test_round_trip(self):
        data = m.encode(m.EMS, {"rpm": 2500, "throttle": 40, "coolant": 85, "torque": 30,
                                "running": 1, "torque_red": 0, "limp": 1}, alive=7)
        self.assertEqual(len(data), 8)
        name, sender, v = m.decode(m.EMS, data)
        self.assertEqual((name, sender), ("EMS_Engine", "EMS"))
        self.assertEqual((v["rpm"], v["coolant"], v["limp"], v["alive"]), (2500, 85, 1, 7))

    def test_speed_scaling(self):
        v = m.decode(m.ABS, m.encode(m.ABS, {"speed": 87.25}, alive=0))[2]
        self.assertAlmostEqual(v["speed"], 87.25, places=2)

    def test_unknown_id(self):
        self.assertEqual(m.decode(0x7FF, bytes(8))[0], "UNKNOWN")

    def test_nm_and_load_ids(self):
        self.assertEqual(m.decode(m.NM_BASE + 3, bytes(8))[0], "NM")
        self.assertEqual(m.decode(m.LOAD_BASE + 5, bytes(8))[0], "LOAD")


class NetworkTest(unittest.TestCase):
    def test_ignition_off_bus_sleeps(self):
        b = Bench()
        b.run(1.0)
        self.assertEqual(b.ids_between(0.5, 1.0), set(), "network must be asleep at power-up")

    def test_ignition_on_all_messages_flow(self):
        b = Bench()
        b.net.set_input("ignition", 1)
        b.run(2.0)
        ids = b.ids_between(1.0, 2.0)
        for i in (m.EMS, m.ABS, m.TCU, m.BCM, m.IPC):
            self.assertIn(i, ids, hex(i))
        self.assertTrue(any(m.NM_BASE < i < m.NM_BASE + 8 for i in ids), "no NM frames")

    def test_periods(self):
        b = Bench()
        b.net.set_input("ignition", 1)
        b.run(3.0)
        n_ems = sum(1 for (t, i, _) in b.sent if i == m.EMS and 2.0 <= t < 3.0)
        n_bcm = sum(1 for (t, i, _) in b.sent if i == m.BCM and 2.0 <= t < 3.0)
        self.assertTrue(95 <= n_ems <= 105, n_ems)
        self.assertTrue(9 <= n_bcm <= 11, n_bcm)

    def test_alive_counter_increments(self):
        b = Bench()
        b.net.set_input("ignition", 1)
        b.run(1.0)
        alive = [m.decode(i, d)[2]["alive"] for (_, i, d) in b.sent if i == m.EMS]
        self.assertGreater(len(alive), 10)
        self.assertTrue(all((b2 - a) % 256 == 1 for a, b2 in zip(alive, alive[1:])))

    def test_throttle_gives_speed_and_gears(self):
        b = Bench()
        b.net.set_input("ignition", 1)
        b.run(1.0)
        b.net.set_input("throttle", 60)
        b.run(15.0)
        self.assertGreater(b.last(m.EMS)["rpm"], 2000)
        self.assertGreater(b.last(m.ABS)["speed"], 40)
        self.assertGreaterEqual(b.last(m.TCU)["gear"], 3)

    def test_hard_brake_abs_and_torque_reduction(self):
        b = Bench()
        b.net.set_input("ignition", 1)
        b.net.set_input("throttle", 60)
        b.run(15.0)
        b.net.set_input("throttle", 0)
        b.net.set_input("brake", 100)
        b.run(0.3)
        self.assertEqual(b.last(m.ABS)["abs_active"], 1)
        self.assertEqual(b.last(m.EMS)["torque_red"], 1)
        b.run(20.0)
        self.assertLess(b.last(m.ABS)["speed"], 1.0)

    def test_door_open_while_moving_chimes(self):
        b = Bench()
        b.net.set_input("ignition", 1)
        b.net.set_input("throttle", 50)
        b.run(10.0)
        b.net.set_input("doors", 1)
        b.run(0.5)
        self.assertEqual(b.last(m.BCM)["chime"], 1)
        self.assertTrue(b.last(m.IPC)["warnings"] & m.WARN_DOOR)

    def test_silent_ecu_lights_lamp_and_limp(self):
        b = Bench()
        b.net.set_input("ignition", 1)
        b.run(2.0)
        b.net.set_fault("silent", "ABS", True)
        t0 = b.t
        b.run(1.5)
        self.assertNotIn(m.ABS, b.ids_between(t0 + 0.1, b.t))
        self.assertTrue(b.last(m.IPC)["warnings"] & m.WARN_ABS)
        self.assertEqual(b.last(m.TCU)["limp"], 1)
        b.net.set_fault("silent", "ABS", False)
        b.run(1.5)
        self.assertFalse(b.last(m.IPC)["warnings"] & m.WARN_ABS)

    def test_ignition_off_goes_to_sleep_then_wakes(self):
        b = Bench()
        b.net.set_input("ignition", 1)
        b.run(2.0)
        b.net.set_input("ignition", 0)
        b.run(6.0)
        self.assertEqual(b.ids_between(b.t - 1.0, b.t), set(), "bus must be silent after sleep")
        b.net.set_input("ignition", 1)
        t0 = b.t
        b.run(1.0)
        self.assertIn(m.EMS, b.ids_between(t0, b.t))

    def test_ecus_only_react_to_frames_on_the_bus(self):
        b = Bench(bus_ok=False)  # nothing acknowledged: no echo
        b.net.set_input("ignition", 1)
        b.net.set_input("throttle", 60)
        b.run(3.0)
        self.assertEqual(b.net.snapshot()["ecus"]["EMS"]["rpm"], 0, "EMS must not see the ignition")

    def test_corrupt_rpm(self):
        b = Bench()
        b.net.set_input("ignition", 1)
        b.net.set_fault("corrupt", "EMS", True)
        b.run(1.0)
        self.assertEqual(b.last(m.EMS)["rpm"], 9000)
        self.assertTrue(b.last(m.IPC)["warnings"] & m.WARN_RPM)

    def test_load_rate(self):
        b = Bench()
        b.net.set_input("load_fps", 1000)
        b.run(2.0)
        n = sum(1 for (t, i, _) in b.sent if m.LOAD_BASE <= i < m.LOAD_BASE + 16 and 1.0 <= t < 2.0)
        self.assertTrue(950 <= n <= 1050, n)

    def test_babble(self):
        b = Bench()
        b.net.set_fault("babble", None, True)
        b.run(0.1)
        self.assertGreater(sum(1 for (_, i, _) in b.sent if i == m.BABBLE), 50)

    def test_auto_drive_moves_and_stops(self):
        b = Bench()
        b.net.set_input("ignition", 1)
        b.net.set_input("auto", 1)
        b.run(14.0)
        self.assertGreater(b.last(m.ABS)["speed"], 20)
        speeds = []
        for _ in range(80):
            b.run(0.5)
            speeds.append(b.last(m.ABS)["speed"])
        self.assertLess(min(speeds), 1.0, "the drive cycle never came to a stop")

    def test_snapshot(self):
        b = Bench()
        b.net.set_input("ignition", 1)
        b.run(1.0)
        s = b.net.snapshot()
        self.assertEqual(set(s["ecus"]), {"EMS", "ABS", "TCU", "BCM", "IPC"})
        self.assertTrue(s["ecus"]["EMS"]["awake"])
        self.assertEqual(s["inputs"]["ignition"], 1)


if __name__ == "__main__":
    unittest.main()
