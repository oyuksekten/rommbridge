# A small muxer: H.264 (Annex B, a delimiter before each picture, no B pictures) to ICON1.PMF. Written from public descriptions of
# the format: ISO 13818-1's program stream, pspbuild's docs/VIDEO.md, MultimediaWiki, YAPSPD.
import sys, re
PACK, RATE, LEAD, FRAME, FIRST = 2048, 25000, 76850, 3003, 90000
def units(data):
    # access units, each a list of NAL units
    out=[]
    for nal in re.split(b'\0*\0\0\1',data)[1:]:
        kind=nal[0]&31
        if kind==9: out.append([])
        if kind==6 and nal[1]==5: continue  # the encoder's name
        if kind not in (10,11): out[-1].append(nal)
    return [(b''.join(b'\0\0\0\1'+n for n in u), any(n[0]&31==5 for n in u)) for u in out]
be=lambda v,n: v.to_bytes(n,'big')
def stamp(t,mark): return bytes([mark<<4|(t>>30&7)<<1|1])+be((t>>15&0x7FFF)<<1|1,2)+be((t&0x7FFF)<<1|1,2)
def pack_head(scr):
    b,e=divmod(scr,300)
    v=1<<46|(b>>30&7)<<43|1<<42|(b>>15&0x7FFF)<<27|1<<26|(b&0x7FFF)<<11|1<<10|e<<1|1
    return b'\0\0\1\xba'+be(v,6)+be(RATE<<2|3,3)+b'\xf8'
def mux(data,width=144,height=80,buffer=0x55):
    au=units(data); assert au and au[0][1]
    system=bytes.fromhex('000001bb000c80c35180f07fb9e0')+bytes([buffer])+bytes.fromhex('bde008')
    starts=[i for i,(_,key) in enumerate(au) if key]+[len(au)]
    out=[]; clock=3044236*5  # in fifths of a tick of 27 MHz
    for a,b in zip(starts,starts[1:]):
        sizes=[len(u) for u,_ in au[a:b]]; es=b''.join(u for u,_ in au[a:b]); n=b-a
        begin=[sum(sizes[:i]) for i in range(n+1)]
        def build(ends):
            nonlocal clock
            at=0; last=0; packs=[]
            while at<len(es):
                first=at==0; room=PACK-14; extra=b''
                if first:
                    four=(ends+[ends[-1]]*4)[:4]
                    table=b'\1\xe0'+b''.join(be(v,2) for v in four)+bytes(4)+be(2+4*n,2)+be(n,2)
                    table+=b''.join(be(0x80 if i<n-1 else 0,2)+be(s,2) for i,s in enumerate(sizes))
                    extra=system+b'\0\0\1\xbf'+be(len(table),2)+table; room-=len(extra); assert room>22
                def head(st):
                    f=(stamp(FIRST+(a+st)*FRAME,3)+stamp(FIRST+(a+st-1)*FRAME,1)) if st is not None else b''
                    return (0xC0 if f else 0)|first, f+(b'\x1e\x60'+bytes([buffer]) if first else b'')
                st=0 if first else None
                if not first:
                    nxt=next((i for i in range(n) if begin[i]>=at),None)
                    if nxt is not None and nxt-last>=16 and begin[nxt]<at+room-19: st=nxt
                flags,fields=head(st)
                take=min(room-9-len(fields),len(es)-at); spare=room-9-len(fields)-take; pad=b''
                if spare>=6: pad=b'\0\0\1\xbe'+be(spare-6,2)+b'\xff'*(spare-6)
                else: fields+=b'\xff'*spare
                if st is not None: last=st
                owner=max(i for i in range(n) if begin[i]<=at)
                packs.append((owner,extra+b'\0\0\1\xe0'+be(3+len(fields)+take,2)+bytes([0x81,flags,len(fields)])+fields+es[at:at+take]+pad,at,at+take))
                at+=take
            return packs
        packs=build([0]*min(n,4))
        ends=[next(k for k,p in enumerate(packs) if p[2]<begin[i+1]<=p[3]) for i in range(min(n,4))]
        for owner,body,_,_ in build(ends):
            due=max(FIRST+(a+owner-1)*FRAME-LEAD,0)*1500; clock=max(clock,due)
            p=pack_head((clock+2)//5)+body; assert len(p)==PACK; out.append(p); clock+=221184
    end=FIRST+len(au)*FRAME; body=b''.join(out)
    h=b'PSMF0014'+be(PACK,4)+be(len(body),4)+bytes(64)+be(0x3E,4)+be(FIRST,6)+be(end,6)+be(RATE,4)+be(90000,4)+b'\1\1'+be(0x24,4)
    h+=be(FIRST,6)+be(end,6)+be(1,2)+be(0x12,4)+be(1,2)+b'\xe0\0\x20'+bytes([buffer])+bytes(8)+bytes([width//16,height//16,0,0])
    return h.ljust(PACK,b'\0')+body
if __name__=='__main__': open(sys.argv[2],'wb').write(mux(open(sys.argv[1],'rb').read()))
