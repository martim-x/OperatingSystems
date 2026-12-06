"""Black-box acceptance checks for the completed Lab 7 executables."""
import argparse
import csv
import io
from pathlib import Path
import re
import subprocess
import tempfile
import time


def run(build, target, *args, cwd=None, timeout=30, expected=0):
    p = subprocess.run([str(build / target), *args], cwd=cwd, timeout=timeout,
                       capture_output=True, text=True, encoding='utf-8')
    assert p.returncode == expected, (target, p.returncode, p.stderr, p.stdout[-500:])
    return p.stdout


def check(build, full):
    begin = time.monotonic()
    c = run(build, 'Lab-07c')
    assert 14.8 <= time.monotonic() - begin <= 19, c
    pairs = [(int(t), int(n)) for t, n in re.findall(r'wall=(\d+)s iterations=(\d+)', c)]
    assert [t for t, _ in pairs] == [3, 6, 9, 12, 15], c
    ns = [n for _, n in pairs]
    assert ns[0] > 1_000_000 and all(a < b for a, b in zip(ns, ns[1:])), c
    print('PASS 07c: 5 timer events, growing busy counter')
    x = run(build, 'Lab-07x', '--count', '12')
    pairs = [(int(k), int(n)) for k, n in re.findall(r'prime\[(\d+)\]=(\d+)', x)]
    assert pairs == list(enumerate((2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37), 1)), x
    assert re.search(r'elapsed=\d+\.\d+ seconds primes=12\b', x), x
    run(build, 'Lab-07x', '--count', '-1', expected=2)
    run(build, 'Lab-07x', '--seconds', '999999999999999999999999', expected=2)
    print('PASS 07x: index, first 12 primes, elapsed, invalid input')
    with tempfile.TemporaryDirectory(prefix='lab7 run ') as temp:
        targets = [60, 120] if full else [1, 3]
        args = [] if full else list(map(str, targets))
        begin = time.monotonic()
        d = run(build, 'Lab-07d', *args, cwd=temp, timeout=targets[1] + 15)
        duration = time.monotonic() - begin
        events = re.findall(r'(started|finished) pid=(\d+) requested=(\d+)s(?: elapsed=([.\d]+) exit=(\d+))?', d)
        assert [x[0] for x in events] == ['started', 'started', 'finished', 'finished'], d
        assert len({x[1] for x in events[:2]}) == 2, d
        assert {(x[1], x[2]) for x in events[:2]} == {(x[1], x[2]) for x in events[2:]}, d
        assert sorted(int(x[2]) for x in events[:2]) == targets, d
        assert all(x[4] == '0' and int(x[2]) - .025 <= float(x[3]) < int(x[2]) + 3 for x in events[2:]), d
        assert targets[1] - .025 <= duration < targets[1] + (3 if full else .85), (duration, d)
        print(f'PASS 07d: two simultaneous clean workers; parent wall={duration:.3f}s')
    if (build / 'Lab-07tt.exe').exists():
        tt = run(build, 'Lab-07tt', '--count', '3')
        rows = list(csv.DictReader(io.StringIO(tt)))
        assert len(rows) == 10, tt
        assert {(r['mode'], int(r['delay_ms'])) for r in rows} == {(mode, n) for mode in ('normal', 'period1') for n in (1, 5, 10, 15, 20)}, tt
        for row in rows:
            lo, hi, avg, mid = (float(row[f'{x}_ms']) for x in ('min','max','mean','median'))
            assert int(row['count']) == 3 and 0 <= lo <= avg <= hi and lo <= mid <= hi, row
        print('PASS 07tt: 10 cells, ordering of minimum/mean/median/maximum')
        clocks = run(build, 'Lab-07clocks')
        assert len(re.findall(r'^step clock=\S+ raw=[1-9]\d*\b', clocks, re.M)) == 6, clocks
        assert len(re.findall(r'^overhead clock=\S+ ns_per_call=-?\d+\.\d+', clocks, re.M)) == 6, clocks
        print('PASS 07clocks: positive steps and signed net estimates for all six sources')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--full', action='store_true', help='run 07d with default 60/120 s')
    args = parser.parse_args()
    check(args.build.resolve(), args.full)
