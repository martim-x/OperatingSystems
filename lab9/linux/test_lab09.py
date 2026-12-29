"""Native WSL integration tests on disposable Linux filesystem fixtures."""
from pathlib import Path
import os
import select
import signal
import subprocess
import tempfile
import time

BUILD = Path(__file__).resolve().parent / "build"

def run(name, *args):
    return subprocess.run([BUILD / name, *map(str,args)], capture_output=True, text=True, timeout=5)

class Live:
    def __init__(self, name, *args):
        self.p=subprocess.Popen([BUILD / name,*map(str,args)],stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.data=b""
    def wait(self, marker, timeout=5, after=0):
        marker=marker.encode()
        deadline=time.monotonic()+timeout
        while marker not in self.data[after:]:
            left=deadline-time.monotonic()
            if left<=0: raise AssertionError((marker,self.data))
            if select.select([self.p.stdout],[],[],left)[0]:
                chunk=os.read(self.p.stdout.fileno(),65536)
                if not chunk: raise AssertionError((marker,self.data,self.p.poll()))
                self.data+=chunk
        return self.data.decode()
    def send(self,s):
        self.p.stdin.write(s.encode()); self.p.stdin.flush()
    def close(self):
        if self.p.poll() is None:
            self.p.terminate()
            try: self.p.wait(timeout=3)
            except subprocess.TimeoutExpired: self.p.kill(); self.p.wait()
        self.p.stdin.close(); self.p.stdout.close()

def descriptors(pid):
    result=[]
    for p in Path(f"/proc/{pid}/fd").iterdir():
        try: result.append(os.readlink(p))
        except FileNotFoundError: pass
    return result

with tempfile.TemporaryDirectory(prefix="lab09-") as tmp:
    root=Path(tmp)
    text=root/"text file.txt"
    text.write_text("Student: Марушко\n",encoding="utf-8")
    a=run("Lab-09a",text)
    assert a.returncode==0 and "Type: regular file" in a.stdout
    assert "Student: Марушко" in a.stdout and f"Size: {text.stat().st_size} B" in a.stdout
    assert all(x in a.stdout for x in ("Created:", "Accessed:", "Modified:", "KiB;", "MiB;", "KB;", "MB"))
    binary=root/"binary.txt"; binary.write_bytes(b"\x00\xff\x01")
    a=run("Lab-09a",binary)
    assert a.returncode==0 and "output skipped" in a.stdout and "\x00" not in a.stdout
    assert run("Lab-09a",root/"missing").returncode!=0
    assert run("Lab-09a",root).returncode!=0
    assert run("Lab-09a").returncode==2
    empty=root/"empty"; empty.touch()
    assert run("Lab-09a",empty).returncode==0
    print("09a PASS: UTF-8, binary refusal, timestamps, size, errors, empty")

    students=root/"students.txt"; students.write_text("Ivanov\nPetrov\n",encoding="utf-8")
    b=Live("Lab-09b")
    try:
        b.wait("Choice: ")
        assert str(students) not in descriptors(b.p.pid)
        b.send(f"1\n{students}\n")
        b.wait("Opened: fd=")
        assert str(students) in descriptors(b.p.pid)
        b.send("2\n0\nFirst\n2\n-1\nLast\n2\n3\nMiddle\n5\n")
        b.wait("5: Last")
        assert students.read_text()=="First\nIvanov\nMiddle\nPetrov\nLast\n"
        b.send("4\n0\n4\n-1\n4\n3\n3\n0\n3\n-1\n3\n2\n5\n")
        b.wait("2: Petrov")
        assert students.read_text()=="Ivanov\nPetrov\n"
        n=len(b.data)
        b.send("2\n99\nInvalid\n3\n-2\n4\n99\n5\n")
        b.wait("2: Petrov",after=n)
        assert b.data[n:].count(b"ERROR:")==3 and students.read_text()=="Ivanov\nPetrov\n"
        n=len(b.data); b.send("6\n5\n")
        b.wait("ERROR: No valid open file",after=n)
        assert str(students) not in descriptors(b.p.pid)
        n=len(b.data); b.send("6\n1\n"+str(root/"missing")+"\n")
        b.wait("open: No such file",after=n)
        n=len(b.data); b.send("1\n"+str(empty)+"\n3\n0\n2\n-1\nOnly\n4\n0\n3\n-1\n5\n6\n0\n")
        b.wait("(empty)",after=n)
        assert b.p.wait(timeout=5)==0 and empty.read_text()==""
        print("09b PASS: open/close via /proc/PID/fd, all positions, persistence, invalid input, empty")
    finally: b.close()

    watched=root/"watch"; watched.mkdir()
    (watched/"existing").write_text("initial")
    (watched/"subdir").mkdir()
    (watched/"subdir"/"nested").touch()
    c=Live("Lab-09c",watched)
    try:
        c.wait("Watching first level")
        assert b'"existing"' in c.data and b'"subdir"' in c.data and b'nested' not in c.data
        f=watched/"demo"; f.write_text("test")
        f.read_text(); f.chmod(0o600)
        f.rename(watched/"renamed"); (watched/"renamed").unlink()
        (watched/"newdir").mkdir(); (watched/"newdir").rmdir()
        for event in ("IN_CREATE","IN_OPEN","IN_MODIFY","IN_CLOSE_WRITE","IN_ACCESS",
            "IN_CLOSE_NOWRITE","IN_ATTRIB","IN_MOVED_FROM","IN_MOVED_TO","IN_DELETE"):
            c.wait(event)
        c.wait('name="newdir"')
        assert b"[directory]" in c.data and b"cookie=" in c.data
        c.p.send_signal(signal.SIGINT)
        c.wait("Watcher closed.")
        assert c.p.wait(timeout=5)==0
        print("09c PASS: first-level listing, create/write/read/attrib/rename/delete, directory flag, Ctrl+C")
    finally: c.close()
    selfdir=root/"self"; selfdir.mkdir()
    c=Live("Lab-09c",selfdir)
    try:
        c.wait("Watching first level")
        moved=root/"self-moved"; selfdir.rename(moved)
        c.wait("IN_MOVE_SELF")
        moved.rmdir()
        c.wait("IN_DELETE_SELF")
        c.wait("IN_IGNORED")
        assert c.p.wait(timeout=5)==0
        print("09c PASS: watched directory moved/deleted, automatic watch removal")
    finally: c.close()
    assert run("Lab-09c",root/"missing").returncode!=0
    assert run("Lab-09c",text).returncode!=0
    assert run("Lab-09c").returncode==2
    print("All 3 native integration groups passed.")
