# Reads a PMF back without pmf.py: every pack, stamp and index entry, and the decoder's buffer.
import sys
d=open(sys.argv[1],'rb').read(); u=lambda o,n:int.from_bytes(d[o:o+n],'big')
assert d[:8]==b'PSMF0014' and u(8,4)==2048 and u(12,4)==len(d)-2048 and len(d)%2048==0
print('bytes',len(d),'packs',len(d)//2048-1,'end stamp',u(0x5A,6),'streams',u(0x80,2),'entry',d[0x82:0x92].hex(),'size',d[0x8e]*16,d[0x8f]*16)
def ts(o): return (d[o]>>1&7)<<30|(u(o+1,2)>>1)<<15|u(o+3,2)>>1
es=b'';prev=-1;tables=[];arr=[];stamps=[]
for p in range(2048,len(d),2048):
    assert u(p,4)==0x1BA
    v=u(p+4,6); scr=((v>>43&7)<<30|(v>>27&0x7FFF)<<15|v>>11&0x7FFF)*300+(v>>1&511); assert scr>prev; assert u(p+10,3)>>2==25000
    if prev>=0: assert scr-prev>=44236
    prev=scr;o=p+14;first=len(es)
    while o<p+2048:
        c=u(o,4);n=u(o+4,2);q=o+6
        if c==0x1BF: tables.append((len(es),d[q:q+n],p))
        elif c==0x1E0:
            fl,hl=d[q+1],d[q+2]
            if fl&0xC0==0xC0: stamps.append((len(es),ts(q+3),ts(q+8)))
            es+=d[q+3+hl:q+n]
        else: assert c in(0x1BB,0x1BE),hex(c)
        o=q+n
    assert o==p+2048; arr.append((scr/300,first,len(es)))
begin=[];
for at,t,p in tables:
    n=int.from_bytes(t[16:18],'big'); assert t[:2]==b'\1\xe0' and len(t)==18+4*n and at==(begin[-1][1] if begin else 0); o=at
    for i in range(n):
        s=int.from_bytes(t[20+4*i:22+4*i],'big'); assert es[o:o+5]==b'\0\0\0\1\x09',(i,es[o:o+6]); begin.append((o,o+s)); o+=s
assert begin[-1][1]==len(es)
idx={b[0]:i for i,b in enumerate(begin)}
# a stamp belongs to the first picture that begins in its packet
for at,pts,dts in stamps:
    i=next(i for i,b in enumerate(begin) if b[0]>=at); assert pts==90000+i*3003 and dts==pts-3003
worst=0;late=-1e9
for i,(a,b) in enumerate(begin):
    dts=90000+(i-1)*3003; full=max(t for t,f,e in arr if f<b); late=max(late,full-dts)
    # t: when a pack begins to arrive; what is in the buffer just before this picture leaves
    worst=max(worst,sum(min(e,len(es))-f for t,f,e in arr if t<=dts)-a)
print('pictures',len(begin),'groups',[int.from_bytes(t[16:18],'big') for _,t,_ in tables],'largest picture',max(b-a for a,b in begin),'video bytes',len(es))
print('latest arrival before decoding, ms',round(-late/90,1),'most in the buffer',worst,'of',0x55*1024,'stamps',len(stamps))
