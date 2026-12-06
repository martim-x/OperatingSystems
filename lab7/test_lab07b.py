import math
import os
import re
import signal
import subprocess
import sys
import time
import unittest
from pathlib import Path


EXE = Path(sys.argv.pop(1)).resolve()


class IterationCounter(unittest.TestCase):
    def test_checkpoints_and_timing_basis(self):
        self.assertTrue(EXE.is_file(), f'Lab-07b not built: {EXE}')
        linux = sys.platform.startswith('linux')
        started = time.monotonic()
        with subprocess.Popen([EXE], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                              encoding='ascii') as process:
            try:
                if sys.platform == 'linux':
                    time.sleep(1)
                    process.send_signal(signal.SIGSTOP)
                    try:
                        pid, status = os.waitpid(process.pid, os.WUNTRACED)
                        self.assertEqual(pid, process.pid)
                        self.assertTrue(os.WIFSTOPPED(status))
                        time.sleep(2)
                    finally:
                        if process.poll() is None:
                            process.send_signal(signal.SIGCONT)
                output, error = process.communicate(timeout=40)
            finally:
                if process.poll() is None:
                    process.kill()
                    process.communicate()
        elapsed = time.monotonic() - started
        self.assertEqual(process.returncode, 0, error)
        lines = output.splitlines()
        self.assertEqual(len(lines), 4 if linux else 3, output)
        reports = []
        for line in lines[:3]:
            match = re.fullmatch(r'(cpu|wall)=(5|10|15)s iterations=([0-9]+)', line)
            if match is None:
                self.fail(output)
            reports.append(match.groups())
        self.assertEqual([m[0] for m in reports], ['cpu' if linux else 'wall'] * 3)
        self.assertEqual([int(m[1]) for m in reports], [5, 10, 15])
        a, b, c = (int(m[2]) for m in reports)
        self.assertLess(0, a)
        self.assertLess(a, b)
        self.assertLess(b, c)
        self.assertGreaterEqual(elapsed, 16.8 if linux else 14.8)
        if linux:
            wall = re.fullmatch(r'wall=([0-9]+\.[0-9]+)s', lines[3])
            if wall is None:
                self.fail(output)
            self.assertTrue(math.isclose(float(wall[1]), elapsed, abs_tol=0.5))
        print(output, end='', flush=True)


if __name__ == '__main__':
    unittest.main()
