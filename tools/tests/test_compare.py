"""Tests for diff_runs in tools/compare_dumps.py."""

import unittest

from compare_dumps import diff_runs


class DiffRunsTest(unittest.TestCase):
    def test_no_difference(self):
        self.assertEqual(diff_runs(b"\x01\x02\x03", b"\x01\x02\x03"), [])
        self.assertEqual(diff_runs(b"", b""), [])

    def test_single_byte(self):
        self.assertEqual(diff_runs(b"hello", b"hallo"), [(1, 1)])

    def test_nearby_differences_join(self):
        # Differences at 2 and 5 are 3 apart: within the gap, one run.
        self.assertEqual(diff_runs(b"\0" * 10, b"\0\0X\0\0Y\0\0\0\0", gap=3), [(2, 4)])

    def test_distant_differences_stay_apart(self):
        a = b"\0" * 16
        b = b"\0\0X" + b"\0" * 10 + b"Y\0\0"
        self.assertEqual(diff_runs(a, b, gap=4), [(2, 1), (13, 1)])

    def test_gap_boundary(self):
        a, b = b"\0" * 8, b"X\0\0\0\0Y\0\0"  # 5 apart
        self.assertEqual(diff_runs(a, b, gap=5), [(0, 6)])
        self.assertEqual(diff_runs(a, b, gap=4), [(0, 1), (5, 1)])

    def test_extra_bytes_count_as_different(self):
        self.assertEqual(diff_runs(b"same", b"same+++"), [(4, 3)])
        self.assertEqual(diff_runs(b"same+++", b"same"), [(4, 3)])


if __name__ == "__main__":
    unittest.main()
