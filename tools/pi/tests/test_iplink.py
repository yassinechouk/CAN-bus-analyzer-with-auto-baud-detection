"""Tests for reading the bit rate really applied by the CAN chip (ip -details -json link show)."""
import json
import unittest

from ecusim.iplink import RATE_MAX, RATE_MIN, actual_bitrate, check_rate


def ip_json(bitrate=None):
    info = {"clock": 6000000}
    if bitrate is not None:
        info["bittiming"] = {"bitrate": bitrate, "sample_point": "0.875", "tq": 166, "brp": 1}
    return json.dumps([{"ifname": "can0", "linkinfo": {"info_kind": "can", "info_data": info}}])


class IpLinkTest(unittest.TestCase):
    def test_actual_bitrate(self):
        self.assertEqual(actual_bitrate(ip_json(83333)), 83333)
        self.assertEqual(actual_bitrate(ip_json(47619)), 47619)

    def test_interface_down_or_garbage(self):
        self.assertIsNone(actual_bitrate(ip_json(None)))
        self.assertIsNone(actual_bitrate("not json"))
        self.assertIsNone(actual_bitrate("[]"))

    def test_range(self):
        self.assertEqual((RATE_MIN, RATE_MAX), (5000, 1000000))
        self.assertIsNone(check_rate(0))          # 0 = bus off, allowed
        self.assertIsNone(check_rate(5000))
        self.assertIsNone(check_rate(1000000))
        self.assertIn("5 000", check_rate(4999))
        self.assertIn("1 000 000", check_rate(1000001))


if __name__ == "__main__":
    unittest.main()
