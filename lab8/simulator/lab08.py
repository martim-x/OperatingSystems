import argparse
import random
import threading
import time
from collections import Counter, OrderedDict


class Memory:
    page = 32

    def __init__(self, rng, scale):
        self.ram = [0] * 1024
        self.swap = [0] * 2048
        self.tables = [{} for _ in range(10)]
        self.resident = OrderedDict()
        self.free_ram = list(reversed(range(32)))
        self.free_swap = list(reversed(range(64)))
        self.rng, self.scale = rng, scale
        self.faults = self.transfers = 0
        self.swap_time = 0.0

    def delay(self, low, high):
        seconds = self.rng.uniform(low, high)
        time.sleep(seconds * self.scale)
        return seconds

    def transfer(self):
        self.transfers += 1
        self.swap_time += self.delay(.300, .400)

    def frame(self, key):
        tid, vpn = key
        table = self.tables[tid]
        if vpn in table and table[vpn][0] == 'ram':
            self.resident.move_to_end(key)
            return table[vpn][1]
        saved = None
        if vpn in table:
            self.faults += 1
            slot = table[vpn][1]
            saved = self.swap[slot * 32:(slot + 1) * 32]
            self.free_swap.append(slot)
            self.transfer()
        if self.free_ram:
            frame = self.free_ram.pop()
        else:
            victim, frame = self.resident.popitem(last=False)
            slot = self.free_swap.pop()
            self.swap[slot * 32:(slot + 1) * 32] = self.ram[frame * 32:(frame + 1) * 32]
            self.tables[victim[0]][victim[1]] = ('swap', slot)
            self.transfer()
        self.ram[frame * 32:(frame + 1) * 32] = saved if saved is not None else [0] * 32
        table[vpn] = ('ram', frame)
        self.resident[key] = frame
        return frame

    def resize(self, tid, old, size):
        table = self.tables[tid]
        need = (size + 31) // 32
        if sum(map(len, self.tables)) - len(table) + need > 96:
            return old
        for vpn in range(len(table) - 1, need - 1, -1):
            where, index = table.pop(vpn)
            if where == 'ram':
                del self.resident[tid, vpn]
                self.free_ram.append(index)
            else:
                self.free_swap.append(index)
        # Reserve backing without fetching or writing physical memory yet.
        for vpn in range(len(table), need):
            if self.free_ram:
                self.frame((tid, vpn))
            else:
                slot = self.free_swap.pop()
                self.swap[slot * 32:(slot + 1) * 32] = [0] * 32
                table[vpn] = ('swap', slot)
        return size

    def access(self, tid, address, size, value=None):
        if not 0 <= address < size <= 1024:
            raise IndexError(address)
        vpn, offset = divmod(address, 32)
        physical = 32 * self.frame((tid, vpn)) + offset
        self.delay(.030, .040)
        if value is not None:
            self.ram[physical] = value
        return self.ram[physical]


def run(seed, scale):
    rng = random.Random(seed)
    mem = Memory(rng, scale)
    sizes = [mem.resize(i, 0, 144 + 17 * i) for i in range(10)]
    live = list(range(10))
    expected = [{} for _ in live]
    gates = [threading.Event() for _ in live]
    finished = threading.Event()
    stopping = threading.Event()
    done = [False] * 10
    errors = []
    counts = Counter()
    faults = Counter()
    io_time = [0.0] * len(live)
    runtime = [0.0] * len(live)

    def worker(tid):
        while True:
            gates[tid].wait()
            gates[tid].clear()
            if stopping.is_set():
                return
            start = time.monotonic()
            before = mem.faults, mem.swap_time
            try:
                old = sizes[tid]
                action = rng.randrange(100)
                if action < 40:
                    sizes[tid] = mem.resize(tid, old, min(1024, old + rng.randint(64, 128)))
                    counts['allocate' if sizes[tid] > old else 'denied'] += 1
                elif action < 80:
                    sizes[tid] = mem.resize(tid, old, max(0, old - rng.randint(32, 64)))
                    expected[tid] = {k: v for k, v in expected[tid].items() if k < sizes[tid]}
                    counts['free'] += 1
                else:
                    sizes[tid] = mem.resize(tid, old, 0)
                    done[tid] = True
                    counts['exit'] += 1
                size = sizes[tid]
                if size:
                    saved = expected[tid]
                    address = rng.choice(list(saved)) if saved and rng.random() < .5 else rng.randrange(size)
                    if address in saved:
                        if mem.access(tid, address, size) != saved[address]:
                            raise RuntimeError('page contents changed')
                    else:
                        saved[address] = rng.randrange(1, 1000000)
                        mem.access(tid, address, size, saved[address])
            except Exception as exc:
                errors.append(exc)
                done[tid] = True
            finally:
                time.sleep(max(0, scale - (time.monotonic() - start)))
                faults[tid] += mem.faults - before[0]
                io_time[tid] += mem.swap_time - before[1]
                runtime[tid] += time.monotonic() - start
                finished.set()
            if done[tid]:
                return

    workers = [threading.Thread(target=worker, args=(i,)) for i in live]
    for t in workers:
        t.start()
    start = time.monotonic()
    cycles = 0
    next_report = start + 10

    def stats(label):
        print(f'{label} t={time.monotonic()-start:.3f}s cycles={cycles} '
              f'ram={(32-len(mem.free_ram))*32}/1024 swap={(64-len(mem.free_swap))*32}/2048 '
              f'faults={mem.faults} transfers={mem.transfers} simulated_io={mem.swap_time:.3f}s', flush=True)
        print('ID   state   requested   RAM   swap   faults   active_s   io_s')
        for i, table in enumerate(mem.tables):
            ram = sum(place == 'ram' for place, _ in table.values())
            swap = len(table) - ram
            state = 'done' if done[i] else 'live'
            print(f'T{i}   {state}    {sizes[i]:8}  {ram*32:4}   {swap*32:4}'
                  f'   {faults[i]:6}   {runtime[i]:8.3f}   {io_time[i]:.3f}', flush=True)

    print(f'seed={seed} scale={scale} threads=10 sizes={sizes}', flush=True)
    stats('initial')
    try:
        while live:
            tid = rng.choice(live)
            finished.clear()
            gates[tid].set()
            finished.wait()
            if errors:
                raise errors[0]
            if done[tid]:
                live.remove(tid)
            cycles += 1
            if (scale == 0 and cycles % 10 == 0) or (scale != 0 and time.monotonic() >= next_report):
                stats('periodic')
                next_report += 10
    finally:
        stopping.set()
        for gate in gates:
            gate.set()
        for t in workers:
            t.join()
    stats('final')
    print(dict(counts), flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--seed', type=int, default=42)
    parser.add_argument('--fast', action='store_true', help='omit real delays for verification')
    args = parser.parse_args()
    run(args.seed, 0 if args.fast else 1)
