"""Verify that clock estimates are backed by adequate sampling and raw pairs."""
import csv
import re
import statistics
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


EXE = Path(sys.argv.pop(1)).resolve()


class ClockMeasurements(unittest.TestCase):
    def test_long_sampling_and_recomputable_signed_costs(self):
        names = ('GetTickCount64', 'QPC', 'GetSystemTimeAsFileTime',
                 'GetSystemTimePreciseAsFileTime', 'timeGetTime', 'RDTSC')
        with tempfile.TemporaryDirectory() as d:
            raw = Path(d) / 'pairs.csv'
            p = subprocess.run([EXE, '--raw', raw], capture_output=True, text=True, timeout=30)
            self.assertEqual(p.returncode, 0, p.stderr)
            self.assertTrue(raw.is_file(), 'missing raw QPC batch pairs')
            with raw.open(newline='') as f:
                rows = list(csv.DictReader(f))
        hz = int(re.search(r'^qpc_hz=(\d+)$', p.stdout, re.M)[1])
        steps = re.findall(r'^step clock=(\S+) raw=(\d+) changes=(\d+) back=(\d+)', p.stdout, re.M)
        summaries = re.findall(r'^overhead clock=(\S+) ns_per_call=([-\d.]+) range=([-\d.]+)\.\.([-\d.]+) pairs=(\d+)$', p.stdout, re.M)
        self.assertEqual([x[0] for x in steps], list(names))
        self.assertEqual([x[0] for x in summaries], list(names))
        self.assertEqual(len(rows), len(names) * 11)
        for (clock, raw, changes, _), (_, median, lo, hi, count) in zip(steps, summaries):
            self.assertGreater(int(raw), 0)
            self.assertGreaterEqual(int(changes), 100, clock)
            self.assertEqual(int(count), 11)
            subset = [r for r in rows if r['clock'] == clock]
            self.assertEqual([int(r['pair']) for r in subset], list(range(1, 12)))
            self.assertEqual([r['first'] for r in subset], ['control', 'clock'] * 5 + ['control'])
            self.assertTrue(all(int(r['calls']) >= 1_000_000 for r in subset))
            values = [(int(r['clock_ticks']) - int(r['control_ticks'])) * 1e9 / hz / int(r['calls'])
                      for r in subset]
            for shown, actual in zip((median, lo, hi), (statistics.median(values), min(values), max(values))):
                self.assertAlmostEqual(float(shown), actual, delta=0.00051, msg=clock)


if __name__ == '__main__':
    unittest.main()
