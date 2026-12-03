"""Tests for the plain-language event texts shown under "What happened"."""
import unittest

from narrate import command_text, pi_log_text


class NarrateTest(unittest.TestCase):
    def test_commands(self):
        self.assertEqual(command_text({"cmd": "bitrate", "value": 250000}), "You set the bus to 250 kbit/s")
        self.assertEqual(command_text({"cmd": "bitrate", "value": 1000000}), "You set the bus to 1 Mbit/s")
        self.assertEqual(command_text({"cmd": "bitrate", "value": 83333}), "You set the bus to 83.3 kbit/s")
        self.assertEqual(command_text({"cmd": "bitrate", "value": 0}), "You switched the bus off")
        self.assertEqual(command_text({"cmd": "fault", "kind": "silent", "ecu": "ABS", "on": True}), "You killed the brakes ECU")
        self.assertEqual(command_text({"cmd": "fault", "kind": "silent", "ecu": "ABS", "on": False}), "You revived the brakes ECU")
        self.assertEqual(command_text({"cmd": "fault", "kind": "babble", "on": True}), "A babbling node floods the bus")
        self.assertEqual(command_text({"cmd": "fault", "kind": "corrupt", "ecu": "EMS", "on": True}), "The engine now reports 9000 rpm")
        self.assertEqual(command_text({"cmd": "input", "key": "ignition", "value": 1}), "Ignition on")
        self.assertEqual(command_text({"cmd": "input", "key": "auto", "value": 0}), "Automatic drive off")

    def test_continuous_controls_are_not_narrated(self):
        for key in ("throttle", "brake", "load_fps", "doors"):
            self.assertIsNone(command_text({"cmd": "input", "key": key, "value": 30}), key)
        self.assertIsNone(command_text({"cmd": "reset_compare"}))
        self.assertIsNone(command_text({"bogus": 1}))

    def test_pi_log_is_shortened(self):
        self.assertEqual(pi_log_text("bus at 250000 bit/s (last frame before the change: 1A0 00, 0 frame(s) drained)"),
                         "Pi: bus now at 250 kbit/s")
        self.assertEqual(pi_log_text("bus off"), "Pi: bus off")
        self.assertEqual(pi_log_text("bad command {}: x"), "Pi: bad command {}: x")


if __name__ == "__main__":
    unittest.main()
