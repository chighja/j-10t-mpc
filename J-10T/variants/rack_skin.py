import numpy as np, math, random, sys
from PIL import Image, ImageDraw, ImageFont, ImageFilter
W,H,S=1280,628,2
SX=[23,343,663,983]; SY=[45,196,346,497]
FB="/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed-Bold.ttf"
FR="/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed.ttf"
def font(p,sz): return ImageFont.truetype(p,int(sz*S))
def hexc(h): return tuple(int(h[i:i+2],16) for i in (0,2,4))
def mix(a,b,t): return tuple(int(a[i]*(1-t)+b[i]*t) for i in range(3))

def panel(base, seed):
    rng=np.random.default_rng(seed)
    w,h=W*S,H*S
    img=np.zeros((h,w,3),float)
    b=np.array(base,float)
    # brushed horizontal grain
    g=rng.normal(0,1,(h,1))
    g=np.repeat(g,w,1)
    from scipy.ndimage import gaussian_filter
    g=gaussian_filter(rng.normal(0,1,(h,w)),(0.6,40))
    g=g/ (g.std()+1e-9)
    yy=np.linspace(0,1,h)[:,None]; xx=np.linspace(0,1,w)[None,:]
    shade=1.0+0.05*(0.5-yy)+ -0.06*((xx-0.5)**2)*2
    for c in range(3): img[:,:,c]=b[c]*shade+g*3.2
    return np.clip(img,0,255).astype('uint8')

def screw(d,cx,cy,r,ang,tone):
    cx*=S;cy*=S;r*=S
    d.ellipse([cx-r-2,cy-r-2,cx+r+2,cy+r+2],fill=tuple(max(0,c-70) for c in tone))
    for i in range(int(r),0,-1):
        t=i/r
        c=mix((235,235,232),(120,120,120),t**1.6)
        d.ellipse([cx-i,cy-i,cx+i,cy+i],fill=c)
    ca,sa=math.cos(ang),math.sin(ang)
    d.line([cx-ca*r*0.85,cy-sa*r*0.85,cx+ca*r*0.85,cy+sa*r*0.85],fill=(60,60,60),width=int(2.2*S))
    d.line([cx-ca*r*0.85+1,cy-sa*r*0.85+1,cx+ca*r*0.85+1,cy+sa*r*0.85+1],fill=(200,200,200),width=1)

def etched(d,xy,text,f,fill,shadow=None,anchor="la"):
    x,y=xy
    if shadow: d.text((x*S+1,y*S+2),text,font=f,fill=shadow,anchor=anchor)
    d.text((x*S,y*S),text,font=f,fill=fill,anchor=anchor)

def build(out, base, ink, inkdim, well, led, title, sub, rows, grid, nameplate=None, seed=1):
    img=Image.fromarray(panel(base,seed),"RGB")
    d=ImageDraw.Draw(img,"RGBA")
    # outer bevel
    d.rectangle([0,0,W*S-1,H*S-1],outline=tuple(min(255,c+40) for c in base)+(255,),width=3*S)
    d.line([0,H*S-2,W*S,H*S-2],fill=(0,0,0,110),width=4*S)
    d.line([0,0,W*S,0],fill=(255,255,255,70),width=3*S)
    # screws
    rnd=random.Random(seed)
    for cx,cy in [(11,11),(W-11,11),(11,H-11),(W-11,H-11)]:
        screw(d,cx,cy,6.5,rnd.uniform(0,3.14),base)
    sh=(0,0,0,110)
    # header
    etched(d,(46,5),title,font(FB,19),ink+(255,),sh)
    tw=d.textlength(title,font=font(FB,19))/S
    etched(d,(46+tw+14,8),sub,font(FR,14),inkdim+(255,),sh)
    # rows legends + rules
    for r,legend in enumerate(rows):
        if not legend: continue
        y=SY[r]-4 if r>0 else None
        if r==0: ly=37
        else: ly=SY[r]-14
        f=font(FB,15)
        label=legend
        x0=26
        tw=d.textlength(label,font=f)/S
        etched(d,(x0,ly-17 if r>0 else ly-17),"",f,ink+(255,))
        # line with legend interrupting
        yl=ly-7 if r>0 else 41
        if r==0: yl=39
        d.line([x0*S,yl*S,(x0+6)*S,yl*S],fill=inkdim+(255,),width=2)
        d.text(((x0+12)*S,yl*S),label,font=f,fill=ink+(255,),anchor="lm")
        d.line([(x0+18+tw)*S,yl*S,(W-26)*S,yl*S],fill=inkdim+(255,),width=2)
    # per-slot decoration
    for r in range(4):
        for c in range(4):
            k=grid[r][c]
            x,y=SX[c],SY[r]
            if k=="k":
                cx,cy=(x+53)*S,(y+53)*S
                # recessed well
                R=60*S
                d.ellipse([cx-R,cy-R,cx+R,cy+R],fill=well+(70,),outline=(0,0,0,90),width=2)
                for i in range(11):
                    a=math.radians(135+27*i)
                    r1,r2=(51 if i in (0,5,10) else 53)*S,57*S
                    d.line([cx+math.cos(a)*r1,cy+math.sin(a)*r1,cx+math.cos(a)*r2,cy+math.sin(a)*r2],fill=ink+(255,),width=int((2.2 if i in (0,5,10) else 1.4)*S))
            elif k=="s":
                d.rounded_rectangle([(x+6)*S,(y+34)*S,(x+292)*S,(y+110)*S],radius=8*S,fill=well+(120,),outline=(0,0,0,120),width=2)
                d.line([(x+8)*S,(y+111)*S,(x+290)*S,(y+111)*S],fill=(255,255,255,55),width=2)
    if nameplate:
        nameplate(d,img)
    img=img.resize((W,H),Image.LANCZOS)
    img.save(out)
    return out
