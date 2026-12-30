"""Pack the app's three vector strokes into Win32 multi-resolution icon resources."""
import struct
from pathlib import Path
def build(rec):
    sizes=[16,24,32,48,64,128]
    blobs=[]
    index=struct.pack('<HHH',0,1,len(sizes))
    offset=6+len(sizes)*16
    for n in sizes:
        mask=((n+31)//32)*4*n
        dib=bytearray(struct.pack('<IiiHHIIiiII',40,n,n*2,1,32,0,4*n*n,0,0,0,0))
        for row in reversed(range(n)):
            for col in range(n):
                rgb=[0,0,0]
                a=0
                for j in range(4):
                    for k in range(4):
                        x,y=(col+(j+.5)/4)/n,(row+(k+.5)/4)/n
                        if max(0,abs(x-.5)-.28)**2 + max(0,abs(y-.5)-.28)**2 > .21**2:
                            continue
                        c=(23,29,36)
                        pos=x+(y-.5)*.32
                        if .23<y<.77:
                            if .225<pos<.355 or .435<pos<.565:c=(83,223,194)
                            if .645<pos<.775:c=(246,250,252)
                        if rec and (x-.74)**2+(y-.735)**2<.039:c=(248,75,76)
                        a+=1
                        for l in range(3):rgb[l]+=c[l]
                dib+=bytes([v//max(1,a) for v in reversed(rgb)]+[round(255*a/16)])
        dib+=bytes(mask)
        index+=struct.pack('<BBBBHHII',n,n,0,0,1,32,len(dib),offset)
        blobs.append(dib)
        offset+=len(dib)
    (Path(__file__).resolve().parents[1]/'src'/('record.ico' if rec else 'app.ico')).write_bytes(index+b''.join(blobs))
build(False)
build(True)
