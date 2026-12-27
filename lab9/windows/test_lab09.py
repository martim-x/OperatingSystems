from pathlib import Path
import subprocess as sp
import tempfile, time, sys, os, signal, ctypes, threading

BIN=Path(sys.argv[1])
def run(name,*args,input=None,code=0):
    p=sp.run([str(BIN/(name+'.exe')),*map(str,args)],input=input,text=True,encoding='utf-8',errors='strict',stdout=sp.PIPE,stderr=sp.STDOUT,timeout=15)
    print(f'\n> {name} {" ".join(map(str,args))}\n{p.stdout}',flush=True)
    assert p.returncode==code,(p.returncode,code,p.stdout)
    return p.stdout

with tempfile.TemporaryDirectory(prefix='lab09-win-test-') as td:
    r=Path(td)
    txt=r/'file.bin';txt.write_text('Timofey\nПривет\n',encoding='utf-8')
    assert 'Binary: no' in run('Lab-09a',txt)
    b=r/'image.txt';b.write_bytes(b'\x89PNG\r\n\x1a\n'+b'\x00'*32)
    assert 'PNG image' in run('Lab-09a',b)
    for label, payload, expected in [
        ('gif-prefix', b'GIF8 is plain text', 'Text:\nGIF8 is plain text'),
        ('gif-header', b'GIF89a is plain text', 'Text:\nGIF89a is plain text'),
        ('gif', bytes.fromhex('47494638396101000100800000000000ffffff2c00000000010001000002024401003b'), 'GIF image'),
        ('bmp', bytes.fromhex('424d3a0000000000000036000000280000000100000001000000010018000000000004000000') + bytes(20), 'BMP image'),
        ('bmp-prefix', b'BM is plain text', 'Text:\nBM is plain text'),
        ('cp1251', 'Привет, мир!'.encode('cp1251'), 'Text:\nПривет, мир!'),
        ('invalid-bom', b'\xef\xbb\xbf' + 'Привет'.encode('cp1251'), 'unrecognized binary'),
        ('invalid-binary', b'\xff\x00\xfd\x01', 'unrecognized binary'),
    ]:
        sample = r / label
        sample.write_bytes(payload)
        assert expected in run('Lab-09a',sample), label
    b=r/'unknown.txt';b.write_bytes(b'\x01\x00\x02')
    assert 'unrecognized binary' in run('Lab-09a',b)
    t=r/'utf16';t.write_text('Привет',encoding='utf-16')
    assert 'Привет' in run('Lab-09a',t)
    t=r/'empty';t.touch()
    assert 'Size: 0 B' in run('Lab-09a',t)
    t=r/'large';t.write_bytes(b'A'*1048576)
    p=sp.run([str(BIN/'Lab-09a.exe'),str(t)],capture_output=True,timeout=15)
    assert p.returncode==0 and b'1048576 B; 1024 KiB; 1 MiB' in p.stdout
    print('1 MiB file: size units verified; text output 1048576 bytes',flush=True)
    assert 'Type: directory' in run('Lab-09a',r)
    run('Lab-09a',r/'absent',code=1)
    run('Lab-09a',code=2)

    students=r/'students.txt';students.write_bytes(b'A\r\nB\r\nC\r\n')
    data='\n'.join(['5','1',str(r/'missing'),'1',str(students),'5','2','0','First','2','-1','Last','2','3','Middle','2','7','End','4','1','4','-1','4','0','4','99','2','-2','Bad','2','99','Bad','3','0','3','-1','3','2','3','99','5','6','5','0'])+'\n'
    s=run('Lab-09b',input=data)
    assert 'Opened: HANDLE=' in s and 'Closed: HANDLE=INVALID_HANDLE_VALUE' in s
    assert 'Added row 1' in s and 'Added row 5' in s and 'Added row 3' in s and 'Added row 7' in s
    assert students.read_bytes()==b'A\r\nB\r\nC\r\nLast\r\n',students.read_bytes()
    assert 'No valid open file' in s and 'Position out of range' in s
    e=r/'empty_students.txt';e.touch()
    s=run('Lab-09b',input=f'1\n{e}\n3\n-1\n2\n-1\nSolo\n4\n-1\n3\n0\n5\n6\n0\n')
    assert e.read_bytes()==b'' and '(empty)' in s

    run('Lab-09c',r/'missing',code=1)
    run('Lab-09c',txt,code=1)
    run('Lab-09c',code=2)
    watch=r/'watch';watch.mkdir()
    (watch/'original.txt').write_text('before')
    (watch/'nested').mkdir()
    # Dedicated console keeps CTRL+BREAK scoped to this child, not the current shell or other applications.
    cmd=[str(BIN/'Lab-09c.exe'),str(watch)]
    p=sp.Popen(cmd,stdout=sp.PIPE,stderr=sp.STDOUT,text=True,encoding='utf-8',creationflags=sp.CREATE_NEW_PROCESS_GROUP)
    lines=[]; ready=threading.Event()
    def consume():
        for l in p.stdout:
            lines.append(l)
            if 'Watching first level' in l:ready.set()
    th=threading.Thread(target=consume,daemon=True);th.start()
    try:
        assert ready.wait(8),lines
        f=watch/'added.txt';f.write_text('one');time.sleep(.15)
        with f.open('a') as h:h.write('two')
        time.sleep(.15)
        ctypes.windll.kernel32.SetFileAttributesW(str(f),0x2)
        time.sleep(.15)
        ctypes.windll.kernel32.SetFileAttributesW(str(f),0x80)
        f.rename(watch/'renamed.txt');time.sleep(.15)
        (watch/'renamed.txt').unlink();time.sleep(.15)
        sub=watch/'newdir';sub.mkdir();time.sleep(.15);sub.rmdir()
        (watch/'nested'/'excluded.txt').write_text('outside first level')
        time.sleep(.25)
        p.send_signal(signal.CTRL_BREAK_EVENT)
        assert p.wait(timeout=8)==0
        th.join(timeout=3)
        s=''.join(lines)
        print('\n> Lab-09c live notification test\n'+s,flush=True)
        for action in ['ADDED','REMOVED','MODIFIED','RENAMED_OLD_NAME','RENAMED_NEW_NAME']:
            assert 'FILE_ACTION_'+action in s,action
        assert 'excluded.txt' not in s and 'Watcher closed.' in s
    finally:
        if p.poll() is None:p.kill();p.wait(timeout=5)
print('LAB09_WINDOWS_USERMODE_PASS',flush=True)
