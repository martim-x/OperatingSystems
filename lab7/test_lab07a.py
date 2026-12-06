import datetime as dt
import os
import re
import subprocess
import sys
import unittest
from pathlib import Path


EXE = Path(sys.argv.pop(1)).resolve()
FORMAT = re.compile(r"(\d{4}–\d{2}–\d{2})–T–(\d{2}:\d{2}:\d{2})([+-]\d{2}:\d{2})")


class LocalTime(unittest.TestCase):
    def read_time(self, zone=None):
        self.assertTrue(EXE.is_file(), f"Lab-07a not built: {EXE}")
        env = os.environ.copy()
        if zone is not None:
            env["TZ"] = zone
        before = dt.datetime.now(dt.timezone.utc).replace(microsecond=0)
        result = subprocess.run([EXE], env=env, capture_output=True, encoding="utf-8", timeout=5)
        after = dt.datetime.now(dt.timezone.utc)
        self.assertEqual(result.returncode, 0, result.stderr)
        match = FORMAT.fullmatch(result.stdout.rstrip("\r\n"))
        self.assertIsNotNone(match, result.stdout)
        date, time, offset = match.groups()
        shown = dt.datetime.fromisoformat(f"{date.replace('–', '-')}T{time}{offset}")
        self.assertLessEqual(before, shown)
        self.assertLessEqual(shown, after)
        return shown

    def test_system_zone_and_single_timestamp(self):
        shown = self.read_time()
        self.assertEqual(shown.utcoffset(), shown.astimezone().utcoffset())

    @unittest.skipIf(os.name == "nt", "Windows uses the configured system zone")
    def test_posix_offset_sign_minutes_and_date_rollover(self):
        for zone, minutes in (("UTC0", 0), ("UTC-5:45", 345), ("UTC3:30", -210),
                              ("UTC-23", 1380), ("UTC23", -1380)):
            with self.subTest(zone=zone):
                self.assertEqual(self.read_time(zone).utcoffset(), dt.timedelta(minutes=minutes))


if __name__ == "__main__":
    unittest.main()
