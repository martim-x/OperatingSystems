import re
import subprocess
import sys
import unittest
from pathlib import Path


executable = Path(sys.argv.pop(1)).resolve()


class Addresses(unittest.TestCase):
    def test_addresses_in_live_mappings(self):
        self.assertTrue(executable.is_file(), 'Lab-08a has not been built')
        with subprocess.Popen([executable], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as child:
            try:
                stdout = child.stdout
                assert stdout is not None
                self.assertEqual(stdout.readline().strip(), f'PID={child.pid}')
                values = {}
                while True:
                    line = stdout.readline().strip()
                    if line == 'Press Enter to exit.':
                        break
                    match = re.fullmatch(r'(\w+)=(0x[0-9a-f]+)', line)
                    if match is None:
                        self.fail(f'Unexpected output: {line!r}')
                    name, value = match.groups()
                    self.assertNotIn(name, values)
                    values[name] = int(value, 16)
                stack = {'local_init', 'local_zero', 'argc', 'argv'}
                static = {'global_init', 'global_zero', 'global_static_init', 'global_static_zero', 'local_static_init', 'local_static_zero'}
                self.assertEqual(set(values), stack | static | {'function', 'main'})
                maps = Path(f'/proc/{child.pid}/maps').read_text().splitlines()
                for name, value in values.items():
                    entries = [line for line in maps if (bounds := [int(n, 16) for n in line.split()[0].split('-')])[0] <= value < bounds[1]]
                    self.assertEqual(len(entries), 1, name)
                    entry = entries[0]
                    self.assertIn('[stack]' if name in stack else str(executable), entry, name)
                    self.assertIn('x' if name in {'function', 'main'} else 'w', entry.split()[1], name)
            finally:
                child.communicate('\n', timeout=5)
            self.assertEqual(child.returncode, 0)


if __name__ == '__main__':
    unittest.main()
