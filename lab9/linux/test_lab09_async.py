"""Native integration tests of Lab-09-async, using disposable Linux data only."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import signal
import subprocess as sp
import tempfile

BIN = Path(__file__).resolve().parent / "build/Lab-09-async"

def run(*args, expected=0):
    p=sp.run([BIN,*map(str,args)],capture_output=True,text=True,timeout=30)
    assert p.returncode==expected,(p.returncode,p.stdout,p.stderr)
    return p

def checksum(p):
    with p.open("rb") as f: return hashlib.file_digest(f,"sha256").hexdigest()

NORMAL_SIZES = [1,65535,65536,65537,2097272,128,0]
CANCEL_SIZE = 64*1024*1024

def make_fixture(source, cancellation=False):
    # Refuse to overwrite any existing directory or user data.
    source.mkdir(parents=True,exist_ok=False)
    if cancellation:
        for i in range(6):
            with (source/f"{i}.bin").open("wb") as f:
                f.write(bytes([i+1])*65536)
                f.truncate(CANCEL_SIZE)
    else:
        for i,size in enumerate(NORMAL_SIZES):
            pattern=bytes((j+i)%256 for j in range(256))
            (source/f"{i:02}.bin").write_bytes((pattern*((size+255)//256))[:size])
        (source/"nested").mkdir()
        (source/"nested"/"not-copied").touch()
        (source/"link").symlink_to("00.bin")

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument("--fixtures", type=Path, help="create a new source directory for manual demonstration")
parser.add_argument("--cancel",action="store_true",help="create six sparse 64-MiB inputs instead of standard test data")
args=parser.parse_args()
if args.fixtures:
    make_fixture(args.fixtures,args.cancel)
    print("Fixture created:",args.fixtures.resolve())
    raise SystemExit(0)
if args.cancel:
    parser.error("--cancel requires --fixtures")

with tempfile.TemporaryDirectory(prefix="lab09-aio-") as tmp:
    root=Path(tmp); source=root/"source"; dest=root/"destination"
    sizes=NORMAL_SIZES
    make_fixture(source)
    p=run(source,dest)
    assert set(x.name for x in dest.iterdir())=={f"{i:02}.bin" for i in range(len(sizes))}
    for i,size in enumerate(sizes):
        name=f"{i:02}.bin"
        assert (dest/name).stat().st_size==size
        assert checksum(dest/name)==checksum(source/name)
    assert "peak_active=4" in p.stdout and "complete=7 partial=0 failed=0" in p.stdout
    assert "100%" in p.stdout
    print("PASS: seven files, four concurrent slots, 64-KiB boundaries, binary SHA256, empty file, nonrecursive listing")

    original=(dest/"00.bin").read_bytes()
    (source/"00.bin").write_bytes(b"changed")
    p=run(source,dest,expected=1)
    assert (dest/"00.bin").read_bytes()==original and "destination open" in p.stderr
    assert run(root/"missing",root/"unused",expected=1)
    assert not (root/"unused").exists()
    assert run(source,source,expected=1)
    (root/"regular").touch()
    assert run(source,root/"regular",expected=1)
    assert run(expected=2)
    empty=root/"empty";empty.mkdir()
    p=run(empty,root/"empty-dest")
    assert "complete=0" in p.stdout and "100%" in p.stdout
    print("PASS: missing source, same directory, invalid destination/arguments, existing file protection, empty source")

    source2=root/"cancel-source";dest2=root/"cancel-dest"
    size=CANCEL_SIZE
    make_fixture(source2,True)
    proc=sp.Popen([BIN,str(source2),str(dest2)],stdout=sp.PIPE,stderr=sp.STDOUT,text=True,bufsize=1)
    transcript=[];interrupted=False
    try:
        for line in proc.stdout:
            transcript.append(line)
            m=re.search(r"Progress \[[^]]+\] (\d+)%",line)
            if m and 0<int(m.group(1))<100 and not interrupted:
                proc.send_signal(signal.SIGINT);interrupted=True
        rc=proc.wait(timeout=15)
        assert interrupted and rc==130,(rc,transcript)
        assert "Interrupted: completed writes retained." in "".join(transcript)
        partial=[]
        for f in dest2.iterdir():
            n=f.stat().st_size
            expected=source2/f.name
            assert 0<=n<=size
            h1=hashlib.sha256();h2=hashlib.sha256()
            with f.open("rb") as a,expected.open("rb") as b:
                while data:=a.read(1024*1024):
                    h1.update(data);h2.update(b.read(len(data)))
            assert h1.digest()==h2.digest(),f
            if 0<n<size:partial.append((f.name,n))
        assert partial, transcript
        print("PASS: SIGINT exit 130; partial files contain exact source prefixes:",partial)
    finally:
        if proc.poll() is None:proc.kill();proc.wait()
        proc.stdout.close()
