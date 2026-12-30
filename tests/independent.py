"""External arithmetic and CLI replay check. Python 3.9+, standard library."""
from pathlib import Path
import csv, io, json, math, os, random, statistics, subprocess, sys, tempfile
cli = Path(sys.argv[1]).resolve()
rng = random.Random(718)
def run(*args, code=0):
    p = subprocess.run([str(cli), *map(str,args)],capture_output=True,timeout=30)
    if p.returncode != code:
        raise AssertionError((args,p.returncode,p.stderr[:120]))
def expected(sample):
    s = sorted(sample)
    n = len(s)
    quant = lambda q: s[math.ceil(q*n)-1]
    low = lambda frac: 1000/statistics.mean(s[-math.ceil(n*frac):])
    return (n,math.fsum(s),1000/statistics.mean(s),statistics.median(s),quant(.95),
            quant(.99),quant(.999),low(.01),low(.001),s[-1])
with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp)
    for i,n in enumerate((1000,999,1001,10001,61,12,50000)):
        s=([2]*500+[32]+[2]*499 if i==0 else [rng.randrange(1400,26000)/1000 for j in range(n)])
        text='Application,ProcessID,SwapChainAddress,MsBetweenPresents,FrameType\n'
        text+=''.join('"=SECRET, C:\\Users\\PRIVATE",983761,0xABCD1234,'+str(x)+',Application\n' for x in s)
        src=root/'путь с пробелами.csv'
        src.write_text(text,encoding='utf-8-sig')
        out=root/f'{i}.json'
        run('analyze',src,out)
        data=json.loads(out.read_bytes())
        for a,b in zip(data['summary'],expected(s)):
            assert math.isclose(a,b,rel_tol=1e-10), (a,b)
        if i==0:
            assert len(data['episodes'])==1 and data['episodes'][0][1]==500
        exported=root/f'{i}.csv'
        run('analyze',out,exported)
        for path in (out,exported):
            for forbidden in [b'SECRET',b'PRIVATE',b'983761,0x',b'ABCD1234',b'Users']:
                assert forbidden not in path.read_bytes()
        for row in list(csv.reader(io.StringIO(exported.read_text())))[1:]:
            assert all(math.isfinite(float(v)) and not v.startswith(('=','+','@')) for v in row)
    test=root/'large.csv'
    with test.open('wb') as f: f.truncate(256*1024**2+1)
    run('analyze',test,code=4)
    for case in ('{"FrameLab":1}', '{"FrameLab":1,"meta":[NaN]}','[[]]', '[]', '{}'):
        broken=root/'broken.json'
        broken.write_text(case)
        run('analyze',broken,code=4)
    # Regression for comparability and cli flag parsing
    a=root/'0.json'
    run('compare',a,'--b',a,code=4)
    run('compare',a,a,a,'--b',a,a,a,'--a-label','Mirage/1/1080/500/1/x/a','--b-label','Mirage/1/1080/500/1/x/b')
    run('analyze',a,a,code=4)
    run('unknown',code=2)
    for args in (('--pid','2.5'),('--pid','0'),('--pid','4294967296'),('--bad',),('--hz',),
                 ('--hz','12'),('--hz','1e500'),('bad.txt',)):
        run('analyze',a,*args,code=2)
    run('compare',a,'--b',a,'--a-label','m/s/r/l/d/x/a/more',code=2)
    original=json.loads(a.read_bytes())
    original['meta'][2:4]=[13,5]
    original['detector'][2]=3.45
    modified=root/'impaired.json'
    modified.write_text(json.dumps(original,separators=(',',':')))
    flat=root/'replay.csv'
    run('analyze',modified,flat)
    again=root/'again.json'
    run('analyze',flat,again)
    restored=json.loads(again.read_bytes())
    assert restored['meta'][2:4]==[13,5] and restored['detector']==original['detector']
    run('compare',flat,'--b',a,'--a-label','m/s/r/l/d/x/a','--b-label','m/s/r/l/d/x/b',code=4)
print('PASS independent arithmetic: 7 datasets, 10 metrics each, replay, privacy, size, A/B, CLI failures')
