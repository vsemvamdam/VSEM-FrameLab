"""Static checks for the shipped LLVM x64 Release. Requires llvm-readobj."""
import hashlib, pathlib, re, subprocess, sys, zipfile
root=pathlib.Path(sys.argv[1])
names={'VSEM-FrameLab.exe','FrameLab-Collector.exe','FrameLab-CLI.exe','FrameLab-Bench.exe','FrameLab-Tests.exe'}
files=sorted(root.glob('*.exe'))
assert {x.name for x in files}==names
system={'kernel32','advapi32','user32','shell32','gdi32','comdlg32','ole32','d2d1','dwrite','dxgi','dwmapi','tdh','d3d11','windowscodecs','psapi'}
for exe in files:
    b=exe.read_bytes()
    header=subprocess.check_output(['llvm-readobj','--file-headers','--coff-imports','--coff-load-config',str(exe)],text=True)
    for flag in ['IMAGE_FILE_MACHINE_AMD64','IMAGE_DLL_CHARACTERISTICS_NX_COMPAT','IMAGE_DLL_CHARACTERISTICS_DYNAMIC_BASE',
                 'IMAGE_DLL_CHARACTERISTICS_HIGH_ENTROPY_VA','IMAGE_DLL_CHARACTERISTICS_GUARD_CF','DependentLoadFlags: 0x800','DebugSize: 0x0']:
        assert flag in header,(exe,flag)
    libs={x.lower() for x in re.findall(r'^  Name: (.+)\.dll$',header,re.I|re.M) if not x.startswith('api-ms-win-crt-')}
    assert not libs-system,(exe,libs-system)
    assert b'asInvoker' in b and b'requireAdministrator' not in b
    for s in [r'/Users/', 'C:\\Users\\','.pdb','ReadProcessMemory','WriteProcessMemory','SetWindowsHookEx','SetThreadAffinityMask','VirtualAllocEx','CreateRemoteThread','RegSetValue','CreateServiceW','SetPriorityClass','URLDownloadToFile','WinHttpOpen','InternetOpenW']:
        assert all(s.encode(enc) not in b for enc in ('ascii','utf-16le')),(exe,s)
    if 'Collector' in exe.name:
        assert not re.search(r'Symbol: (CreateProcess|ShellExecute|WinExec|OpenSCManager|DeleteFile|ControlService)',header)
    print('PASS',exe.name,len(b),'bytes',', '.join(sorted(libs)),'+ UCRT')
manifest=root/'SHA256SUMS.txt'
if manifest.exists():
    actual={p.relative_to(root).as_posix():hashlib.sha256(p.read_bytes()).hexdigest() for p in root.rglob('*') if p.is_file() and p!=manifest}
    declared={s[66:]:s[:64] for s in manifest.read_text().splitlines()}
    assert actual==declared
    print('PASS all',len(actual),'file checksums')
if len(sys.argv)>2:
    with zipfile.ZipFile(sys.argv[2]) as z:
        assert z.testzip() is None
        members=[item.filename for item in z.infolist() if not item.is_dir()]
        wanted={'VSEM-FrameLab/'+p.relative_to(root).as_posix() for p in root.rglob('*') if p.is_file()}
        assert len(members)==len(set(members)) and set(members)==wanted, 'Missing, extra or duplicate ZIP member'
        for i in z.infolist():
            p=pathlib.PurePosixPath(i.filename)
            assert not p.is_absolute() and '..' not in p.parts and p.parts[0]=='VSEM-FrameLab'
            assert p.suffix.lower() not in ('.pdb','.obj','.dll','.etl','.log','.key','.dmp')
            if not i.is_dir():assert z.read(i)==(root/pathlib.Path(*p.parts[1:])).read_bytes()
        print('PASS portable ZIP integrity and release parity')
