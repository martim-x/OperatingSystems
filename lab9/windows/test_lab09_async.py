"""Real Windows Lab-09-async acceptance: synthetic temporary files only.

The interrupt test creates and verifies a dedicated hidden console before
sending CTRL_C_EVENT to group 0; never signal the user's interactive console.
"""
import argparse
import ctypes
from ctypes import wintypes
import hashlib
import os
from pathlib import Path
import queue
import re
import subprocess
import tempfile
import threading
import time


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def fixture(path, size, seed):
    # Deterministic nonzero bytes, including values >= 128; no sparse-file shortcut.
    pattern = bytes((i * 17 + seed * 31) % 256 for i in range(65536))
    with path.open('xb') as f:
        for offset in range(0, size, len(pattern)):
            f.write(pattern[:min(len(pattern), size - offset)])


def run(exe, args, log):
    cmd = [str(exe), *map(str, args)]
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=30)
    text = p.stdout.decode('utf-8', errors='strict')
    log.write_text(f'COMMAND {subprocess.list2cmdline(cmd)}\nEXIT {p.returncode}\n{text}', encoding='utf-8')
    return p.returncode, text


def safe_ctrl_c(pid):
    k = ctypes.WinDLL('kernel32', use_last_error=True)
    k.FreeConsole.argtypes = []; k.FreeConsole.restype = wintypes.BOOL
    k.AttachConsole.argtypes = [wintypes.DWORD]; k.AttachConsole.restype = wintypes.BOOL
    k.GetConsoleProcessList.argtypes = [ctypes.POINTER(wintypes.DWORD), wintypes.DWORD]
    k.GetConsoleProcessList.restype = wintypes.DWORD
    k.SetConsoleCtrlHandler.argtypes = [ctypes.c_void_p, wintypes.BOOL]; k.SetConsoleCtrlHandler.restype = wintypes.BOOL
    k.GenerateConsoleCtrlEvent.argtypes = [wintypes.DWORD, wintypes.DWORD]; k.GenerateConsoleCtrlEvent.restype = wintypes.BOOL
    # This detaches only the Python test process from its inherited console.
    k.FreeConsole()
    require(k.AttachConsole(pid), f'AttachConsole failed: {ctypes.get_last_error()}')
    try:
        pids = (wintypes.DWORD * 16)()
        count = k.GetConsoleProcessList(pids, len(pids))
        require(count == 2 and set(pids[:count]) == {os.getpid(), pid}, 'Not a two-process isolated console; refuse signal')
        require(k.SetConsoleCtrlHandler(None, True), 'Cannot ignore Ctrl+C in test launcher')
        require(k.GenerateConsoleCtrlEvent(0, 0), f'GenerateConsoleCtrlEvent failed: {ctypes.get_last_error()}')
        time.sleep(0.10)
        return 'Dedicated hidden console contained exactly test launcher and copy process; real CTRL_C_EVENT sent.'
    finally:
        k.FreeConsole()
        k.SetConsoleCtrlHandler(None, False)


def interrupt(exe, args, log):
    cmd = [str(exe), *map(str, args)]
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         creationflags=subprocess.CREATE_NEW_CONSOLE, startupinfo=startup)
    received = queue.Queue()
    lines = []
    def drain():
        for raw in iter(p.stdout.readline, b''):
            line = raw.decode('utf-8', errors='strict')
            lines.append(line)
            received.put(line)
        received.put(None)
    thread = threading.Thread(target=drain, daemon=True)
    thread.start()
    try:
        deadline = time.monotonic() + 10
        nonzero = False
        while time.monotonic() < deadline:
            try:
                line = received.get(timeout=0.2)
            except queue.Empty:
                continue
            if line is None:
                break
            if line.startswith('PROGRESS') and re.search(r'\b[1-9][0-9]*/[0-9]+ B\b', line):
                nonzero = True
                break
        require(nonzero, 'No confirmed nonzero progress before Ctrl+C')
        note = safe_ctrl_c(p.pid)
        code = p.wait(timeout=15)
        thread.join(timeout=3)
        require(not thread.is_alive(), 'Console output drain did not finish')
        text = ''.join(lines)
        log.write_text(f'COMMAND {subprocess.list2cmdline(cmd)}\n{note}\nEXIT {code}\n{text}', encoding='utf-8')
        return code, text
    finally:
        # Only the disposable copy process may be terminated if a test fails.
        if p.poll() is None:
            p.terminate()
            p.wait(timeout=5)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--exe', type=Path, required=True)
    ap.add_argument('--logs', type=Path, required=True)
    args = ap.parse_args()
    exe = args.exe.resolve(strict=True)
    log_root = args.logs.resolve()
    log_root.mkdir(parents=True, exist_ok=False)
    summary = []
    with tempfile.TemporaryDirectory(prefix='lab09async-fixture-') as name:
        root = Path(name)
        src = root / 'normal-source'; src.mkdir()
        sizes = [1048579, 1310723, 1048577, 786433, 65536, 65537, 0]
        names = ['file01.bin','file02.bin','file03.bin','file04.bin','file05.bin','\u0444\u0430\u0439\u043b06.bin','zero.bin']
        for i, (filename, size) in enumerate(zip(names, sizes)):
            fixture(src / filename, size, i)
        (src / 'only-first-level').mkdir()
        fixture(src / 'only-first-level' / 'nested.bin', 123, 8)
        dst = root / 'new-destination'
        code, normal = run(exe, [src, dst, '--workers','4','--delay-ms','8'], log_root / 'normal.log')
        require(code == 0, 'Normal copy failed')
        require({p.name for p in dst.iterdir()} == set(names), 'Output inventory mismatch')
        require(all(digest(src / p) == digest(dst / p) for p in names), 'Normal SHA-256 mismatch')
        require('peak_concurrency=4' in normal and 'completed=7 partial=0 failed=0' in normal, 'Four active file slots not demonstrated')
        require(len(re.findall(r'^PROGRESS', normal, re.M)) >= 2, 'No intermediate progress event displayed')
        summary.append('PASS normal: 7 first-level files (0 bytes, exact 64 KiB, 64 KiB+1, Unicode filename), SHA-256 equal, peak 4; destination created.')

        existing = root / 'existing'; existing.mkdir()
        (existing / names[0]).write_bytes(b'EXISTING-SENTINEL\x00')
        code, collision = run(exe, [src, existing, '--workers','3'], log_root / 'collision.log')
        require(code == 2 and (existing / names[0]).read_bytes() == b'EXISTING-SENTINEL\x00', 'Existing file was overwritten or collision not reported')
        require(all(digest(src / p) == digest(existing / p) for p in names[1:]), 'Unrelated files interrupted by collision')
        require('peak_concurrency=3' in collision, '3-slot configuration not demonstrated')
        summary.append('PASS collision: existing sentinel unchanged, other six files hash match, peak 3, exit 2.')

        missing_dest = root / 'must-not-create'
        code, _ = run(exe, [root / 'missing-source', missing_dest], log_root / 'missing-source.log')
        require(code == 1 and not missing_dest.exists(), 'Missing source was accepted')
        code, _ = run(exe, [src, src], log_root / 'same-directory.log')
        require(code == 1, 'Same source and destination accepted')
        code, _ = run(exe, [src, root / 'invalid', '--workers','6'], log_root / 'invalid-workers.log')
        require(code == 1, 'Invalid worker count accepted')
        summary.append('PASS argument errors: missing source, same directory, invalid concurrency.')

        stop_src = root / 'interrupt-source'; stop_src.mkdir()
        for i in range(8):
            fixture(stop_src / f'chunk-{i:02}.bin', 2 * 1024 * 1024 + i, 20 + i)
        for ignore, label in [(False, 'interrupt'), (True, 'interrupt-ignored')]:
            stop_dst = root / label
            require(ctypes.windll.kernel32.SetConsoleCtrlHandler(None, ignore), 'Cannot set parent Ctrl+C mode')
            try:
                code, stopped = interrupt(exe, [stop_src, stop_dst, '--workers','5','--delay-ms','50'], log_root / f'{label}.log')
            finally:
                ctypes.windll.kernel32.SetConsoleCtrlHandler(None, False)
            require(code == 130 and 'STOP  Ctrl+C / Ctrl+Break' in stopped, f'{label}: Ctrl+C exit {code}, expected 130')
            created = sorted(stop_dst.iterdir())
            require(len(created) == 5 and 'not_started=3' in stopped and 'peak_concurrency=5' in stopped, 'Wrong queue state')
            for dest in created:
                data = dest.read_bytes(); original = (stop_src / dest.name).read_bytes()
                require(0 < len(data) < len(original) and data == original[:len(data)], f'Invalid partial file: {dest.name}')
            summary.append(f'PASS real Ctrl+C (parent ignore={ignore}): 5 exact nonempty prefixes; 3 not started, exit 130.')
    text = '\n'.join(summary) + '\nALL CHECKS PASSED\nTemporary synthetic fixtures removed; logs retained.\n'
    (log_root / 'summary.log').write_text(text, encoding='utf-8')
    print(text)
    print('LOGS', log_root)


if __name__ == '__main__':
    main()
