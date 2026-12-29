# PIC1, the PSP menu's background, 480 x 272: many bridges meeting at one node, seen from high above, with our logo and name,
# because the PSP takes its own title away once it shows this picture. Own drawing; the colours and the logo are those of
# shared/logo.svg. How to run: README.md.
import os
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont
REPO=os.path.join(os.path.dirname(os.path.abspath(__file__)),'../..')
GROUND,MARK,LIGHT=[np.array([c>>16,c>>8&255,c&255],np.float32) for c in (0x11151B,0x7FE3D4,0xE6FFFA)]
class Scene:
    def __init__(s,cam,look,fov,center,W=480,H=272,K=4):
        s.W,s.H,s.K=W,H,K; s.size=(W*K,H*K)
        s.cam=np.array(cam,float); f=np.array(look,float)-s.cam; f/=np.linalg.norm(f)
        r=np.cross(f,[0,0,1]); r/=np.linalg.norm(r); s.R=np.array([r,np.cross(r,f),f]); s.f=480/2/np.tan(np.radians(fov)/2)
        s.c=center
        s.Y,s.X=np.mgrid[0:H*K,0:W*K].astype(np.float32); s.X=(s.X+.5)/K; s.Y=(s.Y+.5)/K
        s.img=np.broadcast_to(GROUND,(H*K,W*K,3)).astype(np.float32).copy()
        s.light=Image.new('L',s.size)   # what glows, for the bloom
    def p(s,q):
        v=(np.atleast_2d(np.array(q,float))-s.cam)@s.R.T; z=np.maximum(v[:,2],.05)
        return np.c_[s.c[0]+s.f*v[:,0]/z, s.c[1]-s.f*v[:,1]/z], s.f/z, v[:,2]
    def over(s,col,a): s.img+=(col-s.img)*np.asarray(a,np.float32)[...,None]
    def arr(s,m): return np.asarray(m,np.float32)/255
    def path(s,q,w,a,minw=.7,maxw=9):
        """mask of a 3D line; w: width in world units, a: brightness (number or one a point)"""
        xy,sc,z=s.p(q); m=Image.new('L',s.size); d=ImageDraw.Draw(m); a=np.broadcast_to(a,len(xy)); K=s.K
        for i in np.argsort(-z[:-1]):
            if z[i]<.1 or z[i+1]<.1: continue
            wi=w*(sc[i]+sc[i+1])/2; t=1 if wi>=minw else max(wi/minw,.25); wi=np.clip(wi,minw,maxw)
            v=int(255*np.clip((a[i]+a[i+1])/2*t,0,1)); x0,y0=xy[i]*K; x1,y1=xy[i+1]*K; r=wi*K/2
            if max(abs(x0),abs(y0),abs(x1),abs(y1))>4e4: continue
            n=np.hypot(x1-x0,y1-y0) or 1; nx,ny=-(y1-y0)/n*r,(x1-x0)/n*r
            d.polygon([(x0+nx,y0+ny),(x1+nx,y1+ny),(x1-nx,y1-ny),(x0-nx,y0-ny)],fill=v)
            d.ellipse([x1-r,y1-r,x1+r,y1+r],fill=v); d.ellipse([x0-r,y0-r,x0+r,y0+r],fill=v)
        return m
    def glowing(s,m,col=MARK,a=1,bloom=1):
        s.over(col,s.arr(m)*a)
        if bloom: s.light=Image.fromarray(np.maximum(np.asarray(s.light),(np.asarray(m)*min(a*bloom,1)).astype(np.uint8)))
    def fill(s,q,col,a):
        xy,_,z=s.p(q)
        if (z<.1).any(): return
        m=Image.new('L',s.size); ImageDraw.Draw(m).polygon([tuple(v*s.K) for v in xy],fill=255); s.over(np.array(col,np.float32),s.arr(m)*a)
    def bloom(s,rs=((2,.55),(7,.45),(22,.40))):
        for r,a in rs: s.over(MARK,np.clip(s.arr(s.light.filter(ImageFilter.GaussianBlur(r*s.K)))*a,0,1))
    def disc(s,q,r,a=1,col=MARK,ring=None):
        (xy,),(sc,),_=s.p([q]); d=np.hypot(s.X-xy[0],s.Y-xy[1]); R=r*sc
        c=np.clip((R-d)*s.K+.5,0,1)
        if ring: c=c*np.clip((d-R*ring)*s.K+.5,0,1)
        s.glowing(Image.fromarray((c*255).astype(np.uint8)),col,a)
    def save(s,name,ground=True):
        k=s.K; o=s.img.reshape(s.H,k,s.W,k,3).mean((1,3)); rng=np.random.default_rng(1)
        o=Image.fromarray(np.clip(np.floor(o+.5+.5*(rng.random((s.H,s.W,1))-.5)),0,255).astype(np.uint8))
        # 64 colours are enough for one hue, and make the 24-bit file much smaller
        o.quantize(64,method=Image.Quantize.MEDIANCUT,kmeans=4,dither=Image.Dither.NONE).convert('RGB').save(name,'PNG',optimize=True)
def bez(p,n=48):
    u=np.linspace(0,1,n)[:,None]; v=1-u; p=np.array(p,float); return v**3*p[0]+3*v*v*u*p[1]+3*v*u*u*p[2]+u**3*p[3]
def arch(a,b,h,n=48):
    a,b=np.array(a,float),np.array(b,float); up=np.array([0,0,h*4/3]); return bez([a,a+(b-a)*2/15+up,b-(b-a)*2/15+up,b],n)
def bridge(s,a,b,h,w=.11,half=0,fade=1.,pulse=None,hang=12,deck=True,mirror=.0):
    """one span from a to b (the node). half: half the distance between its two ribs, 0 for one rib"""
    a,b=np.array(a,float),np.array(b,float); d=(b-a)/np.linalg.norm(b-a); side=np.array([-d[1],d[0],0])*half
    n=48; al=np.linspace(0,1,n); f=np.broadcast_to(fade,n) if np.ndim(fade)==0 else fade[0]+(fade[1]-fade[0])*al
    if mirror:
        for q in ([side,-side] if half else [side]):
            m=arch(a+q,b+q,-h*.9,n); s.over(MARK,s.arr(s.path(m,w*.8,f*mirror).filter(ImageFilter.GaussianBlur(1.1*s.K))))
    if half: s.fill([a+side,b+side,b-side,a-side],(0x12,0x22,0x28),.92)
    if half:
        for t in np.linspace(0,1,hang*2+1): s.glowing(s.path([a+(b-a)*t-side,a+(b-a)*t+side],w*.25,.28*np.interp(t,al,f),.4),bloom=.3)
    for q in ([side,-side] if half else [side]):
        pts=arch(a+q,b+q,h,n)
        for t in np.linspace(0,1,hang+2)[1:-1]:
            i=t*(n-1); g=(a+(b-a)*t)[:2]; 
            k=int(np.argmin(np.hypot(*(pts[:,:2]-(g+q[:2])).T)))
            s.glowing(s.path([pts[k],[pts[k][0],pts[k][1],0]],w*.22,.34*f[k],.45),bloom=.3)
        if deck: s.glowing(s.path([a+q+(b-a)*t for t in al],w*.42,.62*f,.6),bloom=.6)
        s.glowing(s.path(pts,w,.95*f))
        if pulse is not None: s.glowing(s.path(pts,w,np.exp(-((al-pulse)/.07)**2)*f),LIGHT)
def backdrop(s,hz=None,cx=325,cy=140,spread=(210,120),amt=.55):
    s.over(np.array([0x0A,0x0D,0x13],np.float32),np.clip(1-s.Y/170,0,1)*.9)
    s.over(np.array([0x1F,0x4A,0x4C],np.float32),amt*np.exp(-((s.X-cx)/spread[0])**2-((s.Y-cy)/spread[1])**2))
def mark(s,x,y,h,a=1):
    """the logo, from shared/logo.svg, its corner at x, y"""
    u=h/28; K=s.K; m=Image.new('L',s.size); d=ImageDraw.Draw(m)
    P=lambda v:(np.array(v,float)*u+[x,y])*K
    d.rounded_rectangle([*P((.2,.2)),*P((27.8,27.8))],radius=7.8*u*K,fill=255); d.rounded_rectangle([*P((1.8,1.8)),*P((26.2,26.2))],radius=6.2*u*K,fill=0)
    def line(q,w=2):
        q=[P(v) for v in q]; r=w*u*K/2
        for i,(a0,b0) in enumerate(zip(q[:-1],q[1:])):
            n=np.hypot(*(b0-a0)) or 1; e=np.array([-(b0-a0)[1],(b0-a0)[0]])/n*r; d.polygon([tuple(a0+e),tuple(b0+e),tuple(b0-e),tuple(a0-e)],fill=255)
        for c in q: d.ellipse([*(c-r),*(c+r)],fill=255)
    line(bez([(6.5,10.5),(8.5,4.5),(19.5,4.5),(21.5,10.5)])); line([(14,10.3),(14,17.5)]); line([(10.9,14.5),(14,17.6),(17.1,14.5)])
    line(bez([(6.8,18.3),(8.6,24.5),(19.4,24.5),(21.2,18.3)]))
    for c in ((6.5,10.5),(21.5,10.5)): c=P(c); r=1.9*u*K; d.ellipse([*(c-r),*(c+r)],fill=255)
    s.over(MARK,s.arr(m.filter(ImageFilter.GaussianBlur(1.5*K)))*.35*a); s.over(MARK,s.arr(m)*a)
def name(s,right,base,size=24,logo=30,shade=.75):
    """logo and name, ending at right, on the line base"""
    K=s.K; F=ImageFont.truetype(REPO+'/shared/fonts/IBMPlexSans-SemiBold.ttf',size*K); w=F.getlength('RomMBridge')/K
    x=right-w; m=Image.new('L',s.size); ImageDraw.Draw(m).text((x*K,base*K),'RomMBridge',font=F,fill=255,anchor='ls')
    cap=size*.70; ly=base-cap/2-logo/2; lx=x-logo-8
    # quiet ground under it
    ex=np.maximum(np.maximum(lx-s.X,s.X-right),0); ey=np.maximum(np.maximum(ly-s.Y,s.Y-ly-logo),0)
    s.over(np.array([0x0C,0x10,0x16],np.float32),shade*np.exp(-(np.hypot(ex,ey)/14)**2))
    mark(s,lx,ly,logo); s.over(np.array([0xF2,0xF7,0xF7],np.float32),s.arr(m))
def ring(r,z=0,n=72): t=np.linspace(0,2*np.pi,n); return np.c_[r*np.cos(t),r*np.sin(t),np.full(n,z)]
def pol(r,deg,z=0): t=np.radians(deg); return np.array([r*np.cos(t),r*np.sin(t),z])

def order(s,items): return sorted(items,key=lambda t:-s.p([pol(t[1]*.55,t[0])])[2][0])
def node(s,r,z=.05,plate=0):
    if plate:
        z0=.02; s.fill(ring(plate,z0),(0x12,0x22,0x28),.95); s.glowing(s.path(ring(plate,z0),.05,.9)); s.glowing(s.path(ring(plate*.72,z0),.03,.4),bloom=.3)
    s.disc((0,0,z),r)
def core(s,r,z=.05): s.disc((0,0,z),r,1,LIGHT,)
BL=((2,.35),(8,.30),(26,.30))
def top(s): name(s,462,60,size=24,logo=30,shade=.8)
def above(out,**k):   # bird's eye, chains of bridges
    s=Scene((3.4,-10.5,11),(0,0,0),47,(318,160),**k); backdrop(s,cy=160,amt=.6)
    I=[(g,.7+j*3.1,.7+(j+1)*3.1,j) for g in (-2,30,92,126,160,196,232,272,316) for j in range(1 if g==92 else 4)]
    for g,r0,r1,j in sorted(I,key=lambda t:-s.p([pol((t[1]+t[2])/2,t[0])])[2][0]):
        F=(1,.55,.28,.14,.05); bridge(s,pol(r1,g),pol(r0,g),.72,w=.085,half=.15,fade=(F[j+1],F[j]),pulse=(.6 if (g//40+j)%3==0 else None),mirror=.13*F[j],hang=8); s.disc(pol(r1,g),.17,F[j+1]+.08)
    node(s,.34,.05,.85); s.bloom(BL); core(s,.19); top(s); s.save(out)
if __name__=='__main__': above(sys.argv[1])
