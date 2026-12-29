# PIC1, the background, 480 x 272, worked out at 4 times the size. Own drawing; the colours are those of shared/logo.svg.
# How to run: README.md.
import os
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont
K=4; W,H=480,272
Y,X=np.mgrid[0:H*K,0:W*K].astype(np.float32); X=(X+.5)/K; Y=(Y+.5)/K
GROUND,MARK,LIGHT=[np.array([c>>16,c>>8&255,c&255],np.float32) for c in (0x11151B,0x7FE3D4,0xE6FFFA)]
def bez(p,n=160):
    u=np.linspace(0,1,n)[:,None]; v=1-u; p=np.array(p,float)
    return v**3*p[0]+3*v*v*u*p[1]+3*v*u*u*p[2]+u**3*p[3]
def dist(pts):
    d=np.full(X.shape,1e9,np.float32); al=np.zeros_like(d)
    L=np.r_[0,np.cumsum(np.hypot(*np.diff(pts,axis=0).T))]; L/=L[-1]
    for (x0,y0),(x1,y1),a,b in zip(pts[:-1],pts[1:],L[:-1],L[1:]):
        dx,dy=x1-x0,y1-y0; t=np.clip(((X-x0)*dx+(Y-y0)*dy)/(dx*dx+dy*dy),0,1)
        q=(X-x0-t*dx)**2+(Y-y0-t*dy)**2; m=q<d; d[m]=q[m]; al[m]=(a+t*(b-a))[m]
    return np.sqrt(d),al
cov=lambda r,d: np.clip((r-d)*K+.5,0,1)
def over(img,col,a): img+= (col-img)*a[...,None]
def save(img,name):
    s=img.reshape(H,K,W,K,3).mean((1,3))
    rng=np.random.default_rng(1)  # a little noise against bands
    s=np.clip(np.floor(s+rng.random((H,W,1))),0,255).astype(np.uint8)
    s=np.where(np.abs(s.astype(int)-GROUND.astype(int)).max(2,keepdims=True)<=1,GROUND.astype(np.uint8),s)
    Image.fromarray(s).save(name,optimize=True)

def name(img):
    # The PSP takes its own title away once it shows this picture, so the name is in it: where the title was, in the app's font.
    font=ImageFont.truetype(os.path.join(os.path.dirname(os.path.abspath(__file__)),'../../shared/fonts/IBMPlexSans-SemiBold.ttf'),22*K)
    a=Image.new('L',(W*K,H*K)); ImageDraw.Draw(a).text((176*K,143*K),'RomMBridge',font=font,fill=255,anchor='ls')
    over(img,np.array([0xF2,0xF5,0xF7],np.float32),np.asarray(a,np.float32)/255)

def b():
    # The mark's bridge as a real one at night, below the title. Its mirror picture in the water is the mark's tray.
    top=np.array([0x0B,0x0E,0x14],np.float32); hz=214.; pk=162.
    img=np.broadcast_to(GROUND,(H*K,W*K,3)).copy()
    over(img,top,np.clip(1-Y/150,0,1))
    glow=np.exp(-((X-326)/210)**2)*np.exp(-np.abs(Y-hz)/46); over(img,np.array([0x1F,0x4A,0x4C],np.float32),.60*glow*np.where(Y<hz,1,.5))
    over(img,np.array([0x0B,0x0F,0x14],np.float32),(Y>hz)*.45)
    # three spans; the light is on the middle one
    ph=hz+1.4*np.sin(X*.09)*np.clip((Y-hz)/20,0,1)
    band=.60+.40*np.sin(Y*2.5+np.sin(X*.07)*.9)
    for x0,x1,s in ((-74,196,.16),(196,456,1.),(456,726,.16)):
        r=(hz-pk)*4/3
        pts=bez([(x0,hz),(x0+(x1-x0)*2/15,hz-r),(x1-(x1-x0)*2/15,hz-r),(x1,hz)])
        d,al=dist(pts); yy=np.interp(X[0],pts[:,0],pts[:,1])[None,:]
        for i in range(1,16):
            x=x0+(x1-x0)*i/16; over(img,MARK,.13*s*cov(.5,np.abs(X-x))*(Y>yy)*(Y<hz))
        over(img,MARK,.20*s*np.exp(-np.maximum(d-2.4,0)/5)*(Y<=hz)*np.clip((Y-140)/20,0,1)); over(img,MARK,.92*s*cov(2.4,d)*(Y<=hz+1))
        if s==1: over(img,LIGHT,.85*np.exp(-((al-.36)/.06)**2)*cov(2.4,d)*(Y<=hz))
        # the water
        m=pts.copy(); m[:,1]=hz+(hz-m[:,1])*.72; e,_=dist(m)
        e=np.abs(e+.9*np.sin(Y*1.7+X*.04))
        over(img,MARK,.30*s*np.exp(-np.maximum(e-1.2,0)/2.0)*band*(Y>hz+1)*np.clip(1-(Y-hz)/70,.2,1))
    along=.16+.84*np.exp(-((X-326)/190)**6)
    over(img,MARK,.26*np.exp(-np.maximum(np.abs(Y-hz)-.9,0)/2.2)*along)
    over(img,MARK,.75*cov(1.,np.abs(Y-hz))*along)
    for x in (196,456):
        r=np.hypot(X-x,Y-hz); over(img,MARK,.40*np.exp(-np.maximum(r-5.4,0)/6)); over(img,MARK,cov(5.4,r))
        over(img,MARK,.22*np.exp(-((X-x)/4)**2)*np.exp(-np.maximum(Y-hz,0)/22)*(Y>hz)*band)
    name(img)
    save(img,sys.argv[1])
b()
