import struct,zlib
from pathlib import Path
def png(n):
    def block(k,b):return struct.pack('>I',len(b))+k+b+struct.pack('>I',zlib.crc32(k+b))
    def pixel(x,y):
        x=(x+.5)*32/n
        y=(y+.5)*32/n
        if max(0,abs(x-16)-10)**2+max(0,abs(y-16)-10)**2>36:return bytes(4)
        if 4<y<14 and 9<x<23 or 17<y<27 and 9<x<23:
            if 10.5<x<21.5 and (5.5<y<12.5 or 18.5<y<25.5):return bytes.fromhex('edfaffff')
            return bytes.fromhex('10233dff')
        if 3<x<8 and 21<y<23 or 4.5<x<6.5 and 19.5<y<24.5 or 3<x<29 and 14.8<y<16:return bytes.fromhex('10233dff')
        if (x-27.5)**2+(y-20.5)**2<2.25:return bytes.fromhex('ff6c69ff')
        if (x-25)**2+(y-23)**2<2.25:return bytes.fromhex('fff1a5ff')
        return bytes.fromhex('54ddceff')
    raw=b''.join(b'\0'+b''.join(pixel(x,y) for x in range(n)) for y in range(n))
    return b'\x89PNG\r\n\x1a\n'+block(b'IHDR',struct.pack('>IIBBBBB',n,n,8,6,0,0,0))+block(b'IDAT',zlib.compress(raw))+block(b'IEND',b'')
sizes=[16,32,48,64,128,256]
header=struct.pack('<HHH',0,1,len(sizes))
data=b''
for n in sizes:
    p=png(n)
    header+=struct.pack('<BBBBHHII',n%256,n%256,0,0,1,32,len(p),6+16*len(sizes)+len(data))
    data+=p
Path(__file__).with_name('controller.ico').write_bytes(header+data)
