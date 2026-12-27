# Frames of ICON1 from the app's own drawing code. 118 pictures at 30000/1001 = 3.94 s. How to run: README.md.
import pathlib, subprocess, sys, numpy as np
from PIL import Image
FPS=30000/1001; N=118
REPO=pathlib.Path(__file__).resolve().parents[2]
rest0, undraw, dark, draw, light = .27, .5, .05, 1.2, 1.2
def moment(i):
    t=i/FPS
    if t<rest0: return 1.2,0
    t-=rest0
    if t<undraw:
        x=t/undraw; return 1.2*(1-x*x*(3-2*x)),0
    t-=undraw
    if t<dark: return 0,0
    t-=dark
    if t<draw: return t,0
    if t<draw+light: return t,1
    return 1.2,0
if __name__=='__main__':
    out=pathlib.Path(sys.argv[1]); out.mkdir(parents=True,exist_ok=True)
    args=[]
    for i in range(N):
        s,l=moment(i); args+=[f'{s:.5f}',str(l)]
    cmd=['docker','run','--rm','--memory','2g','--network','none','-v',REPO.as_posix()+':/work:ro','sb-hosttest:local','bash','-c',
     'g++ -std=c++23 -O2 -I/work/core/include /work/tools/psp_menu/frames.cpp /work/core/source/startup_mark.cpp -o /tmp/f && /tmp/f '+' '.join(args)]
    p=subprocess.Popen(cmd,stdout=subprocess.PIPE)
    S=1792
    icon=np.array(Image.open(REPO/'psp/assets/ICON0.PNG').convert('RGB')).astype(float)
    def place(raw,kx,ky,ox,oy):
        c=Image.new('RGB',(S+4400,S+2400),(17,21,27)); c.paste(raw,(2000,1000))
        ux,uy=64/kx,64/ky  # big pixels for each icon pixel; kx, ky: icon pixels a unit
        x0=2000-ox*ux; y0=1000-oy*uy
        return c.resize((144,80),FILTER,box=(x0,y0,x0+144*ux,y0+80*uy))
    err=lambda im: np.abs(np.array(im).astype(float)-icon)
    for i in range(N):
        raw=Image.frombytes('RGB',(S,S),p.stdout.read(S*S*3))
        if i==0:
            # where the mark sits in ICON0: a search by small steps from logo.svg's own place
            best=(9e9,)
            for f in (Image.BOX,Image.HAMMING,Image.BICUBIC,Image.LANCZOS):
                FILTER=f; v=[2.2174,2.2397,40.956,8.643]; step=[.02,.02,.3,.3]; e=err(place(raw,*v)).mean()
                for _ in range(7):
                    for j in range(4):
                        for d in (-1,1):
                            while True:
                                w=list(v); w[j]+=d*step[j]; q=err(place(raw,*w)).mean()
                                if q<e: v,e=w,q
                                else: break
                    step=[x/2 for x in step]
                if e<best[0]: best=(e,f,v)
            e,FILTER,PL=best
            print('fit to ICON0: mean, filter, place',best,'max',err(place(raw,*PL)).max(),'changed>8:',(err(place(raw,*PL)).max(2)>8).sum())
        place(raw,*PL).save(out/f'icon1-{i:03d}.png')
    sys.exit(p.wait())
