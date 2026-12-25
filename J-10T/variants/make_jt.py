import sys,colorsys
NAME=sys.argv[1]; DELTA=float(sys.argv[2]); OUTDIR=sys.argv[3]
def RC(r,g,b,a=None):
    h,sv,v=colorsys.rgb_to_hsv(r/255,g/255,b/255)
    h=(h+DELTA/360.0)%1.0
    c=tuple(int(round(x*255)) for x in colorsys.hsv_to_rgb(h,sv,v))
    return c if a is None else c+(a,)
import sys,math; sys.path.insert(0,'/home/claude/work'); sys.path.insert(0,'/home/claude/mpc-plugin-builder-sdk/plugins/J-10T/variants')
from rack_skin import *
from PIL import Image, ImageDraw, ImageFont, ImageFilter, ImageChops
OUT=OUTDIR
ARCH=[l.split(':')[0] for l in __import__('subprocess').check_output(['fc-list']).decode().splitlines() if 'Archivo Black' in l][0]
CHAR=RC(42,40,38); INK=RC(255,214,90); DIM=RC(232,160,80); WELL=RC(14,12,10); RED=RC(255,42,30); ORG=RC(255,130,0); YEL=RC(255,208,0); CREAM=RC(255,241,214)
S4=3
# ---------- knob film strip ----------
def knob_frame(v,size=88):
    N=size*S4; im=Image.new('RGBA',(N,N),RC(0,0,0,0)); d=ImageDraw.Draw(im)
    c=N/2
    R=N/2-2*S4
    d.ellipse([c-R,c-R,c+R,c+R],fill=RC(10,9,8,255))                    # well
    a0,a1=135,135+270
    r1=R-5*S4
    d.arc([c-r1,c-r1,c+r1,c+r1],a0,a1,fill=RC(86,66,48,255),width=4*S4)  # track
    if v>0.003: d.arc([c-r1,c-r1,c+r1,c+r1],a0,a0+270*v,fill=ORG+(255,),width=4*S4)
    rc=R-14*S4                                                          # orange skirt
    for i in range(int(rc),0,-1):
        t=i/rc; col=tuple(int(x) for x in (np.array(RC(255,150,50))*(1-t**1.8)+np.array(RC(170,70,14))*(t**1.8)))
        d.ellipse([c-i,c-i,c+i,c+i],fill=col+(255,))
    d.ellipse([c-rc,c-rc,c+rc,c+rc],outline=RC(110,44,8,255),width=2*S4)
    ri=rc*0.62                                                          # dark centre with handle slot
    d.ellipse([c-ri,c-ri,c+ri,c+ri],fill=RC(24,21,19,255),outline=RC(60,40,24,255),width=2*S4)
    ang=math.radians(a0+270*v)
    ca,sa=math.cos(ang),math.sin(ang)
    d.line([c-ca*ri*0.2,c-sa*ri*0.2,c+ca*rc*0.96,c+sa*rc*0.96],fill=YEL+(255,),width=int(3.4*S4))
    d.ellipse([c+ca*rc*0.96-2*S4,c+sa*rc*0.96-2*S4,c+ca*rc*0.96+2*S4,c+sa*rc*0.96+2*S4],fill=YEL+(255,))
    return im.resize((size,size),Image.LANCZOS)
import numpy as np
fr=127
strip=Image.new('RGBA',(88,88*fr))
for i in range(fr): strip.paste(knob_frame(i/(fr-1)),(0,88*i))
strip.save(OUT+'knob.png')

# ---------- logo mark ----------
def shear(img,k):
    w,h=img.size
    return img.transform((w+int(h*k),h),Image.AFFINE,(1,k,-h*k,0,1,0),Image.BICUBIC)
def mark(text,size,sizes=(1,)):
    f=ImageFont.truetype(ARCH,size*4)
    tmp=Image.new('RGBA',(int(f.getlength(text))+80,size*6),RC(0,0,0,0)); d=ImageDraw.Draw(tmp)
    d.text((20,20),text,font=f,fill=CREAM+(255,))
    tmp=shear(tmp,0.22); bb=tmp.getbbox(); tmp=tmp.crop(bb)
    w,h=tmp.size
    out=Image.new('RGBA',(w,h+int(size*4*0.55)),RC(0,0,0,0)); out.paste(tmp,(0,0))
    d=ImageDraw.Draw(out); y=h+int(size*4*0.08); bh=int(size*4*0.11)
    for col in (RED,ORG,YEL):
        d.rounded_rectangle([0,y,w,y+bh],radius=bh//2,fill=col+(255,)); y+=bh+int(bh*0.35)
    return out.crop((0,0,w,y))
# ---------- backgrounds ----------
def bg(out,legends,grid,extra=None,seed=1):
    base=CHAR
    img=Image.fromarray(panel(base,seed),"RGB"); d=ImageDraw.Draw(img,"RGBA")
    d.rectangle([0,0,W*S-1,H*S-1],outline=RC(70,66,62,255),width=3*S)
    d.line([0,H*S-2,W*S,H*S-2],fill=RC(0,0,0,130),width=4*S)
    rnd=random.Random(seed)
    for cx,cy in [(11,11),(W-11,11),(11,H-11),(W-11,H-11)]: screw(d,cx,cy,6.5,rnd.uniform(0,3.14),base)
    # header: logo mark + tag
    lm=mark(NAME,30); lm=lm.resize((int(lm.width*29/lm.height),29),Image.LANCZOS)
    img.paste(lm,(46*S//1 if False else 46*S,5*S),lm) if False else None
    big=lm.resize((lm.width*S,lm.height*S),Image.LANCZOS); img.paste(big,(46*S,3*S),big)
    f=font(FR,14); d.text(((46+lm.width+16)*S,20*S),"MULTI-ENGINE SYNTHESIZER",font=f,fill=DIM+(255,),anchor="lm")
    f=font(FB,13); d.text(((W-44)*S,20*S),"BIG1990",font=f,fill=CREAM+(255,),anchor="rm")
    for r,lg in enumerate(legends):
        if not lg: continue
        yl=41 if r==0 else SY[r]-21
        d.line([26*S,yl*S,32*S,yl*S],fill=DIM+(255,),width=2)
        d.text((38*S,yl*S),lg,font=font(FB,14),fill=INK+(255,),anchor="lm")
        tw=d.textlength(lg,font=font(FB,14))/S
        d.line([(44+tw)*S,yl*S,(W-26)*S,yl*S],fill=RC(150,100,50,255),width=2)
    for r in range(4):
        for c in range(4):
            k=grid[r][c]; x,y=SX[c],SY[r]
            if k=="k":
                cx,cy=(x+53)*S,(y+53)*S; R=60*S
                d.ellipse([cx-R,cy-R,cx+R,cy+R],fill=RC(0,0,0,70),outline=RC(0,0,0,110),width=2)
                for i in range(11):
                    a=math.radians(135+27*i); big_=i in (0,5,10)
                    r1=(52 if big_ else 54)*S; r2=58*S
                    d.line([cx+math.cos(a)*r1,cy+math.sin(a)*r1,cx+math.cos(a)*r2,cy+math.sin(a)*r2],fill=(DIM if not big_ else INK)+(255,),width=int((2.4 if big_ else 1.4)*S))
            elif k in "sf":
                d.rounded_rectangle([(x+6)*S,(y+34)*S,(x+292)*S,(y+110)*S],radius=8*S,fill=RC(0,0,0,90),outline=RC(0,0,0,130),width=2)
                d.line([(x+8)*S,(y+111)*S,(x+290)*S,(y+111)*S],fill=RC(255,255,255,40),width=2)
    if extra: extra(d,img)
    img.resize((W,H),Image.LANCZOS).save(out)
def spaced(d,x,y,text,f,fill,sp,anchor="l"):
    tot=sum(d.textlength(c,font=f) for c in text)+sp*S*(len(text)-1); cx=x*S-(tot/2 if anchor=="m" else 0)
    for c in text:
        d.text((cx+1,y*S+2),c,font=f,fill=RC(0,0,0,120),anchor="lm"); d.text((cx,y*S),c,font=f,fill=fill,anchor="lm"); cx+=d.textlength(c,font=f)+sp*S
def crt_box(d,box):
    x0,y0,x1,y1=[v*S for v in box]
    d.rounded_rectangle([x0-6,y0-6,x1+6,y1+6],radius=22*S//2,fill=RC(80,76,70,255))
    d.rounded_rectangle([x0,y0,x1,y1],radius=14*S//2,fill=RC(18,11,4,255),outline=RC(0,0,0,255),width=3)
G1=["sk f k".replace(" ",""),"kkkk","kkk.","ffff"]
G1=["skfk","kkkk","kkk.","ffff"]
def ex1(d,img):
    crt_box(d,(988,368,1256,448))   # engine name CRT (art drawn on top)
bg(OUT+'bg_main.png',["ENGINE  /  PATCH","OSCILLATORS","FILTER","AMP ENVELOPE"],G1,ex1,seed=11)
G2=["kkk.","kkks","kkk.","...."]
def ex2(d,img):
    d.rounded_rectangle([23*S,494*S,1257*S,600*S],radius=10*S,fill=RC(0,0,0,70),outline=RC(0,0,0,130),width=3)
    big=mark(NAME,110); w=250; h=int(big.height*w/big.width); bm=big.resize((w*S,h*S),Image.LANCZOS)
    img.paste(bm,(60*S,int((547-h/2)*S)),bm)
    spaced(d,820,547,"MICROKLONE · SPROCKET · PLUTO · PRISM · HEXA · CJ-90 · CJ-ORGAN",font(FB,15),DIM+(255,),3,"m")
bg(OUT+'bg_fx.png',["MODULATION","DELAY  (TIME = NOTE VALUE WHEN SYNCED)","REVERB",""],G2,ex2,seed=12)
# ---------- engine name strip (CRT readout, 7 frames, 268x80) ----------
FW,FH=268,80; names=["MICROKLONE","SPROCKET","PLUTO","PRISM","HEXA","CJ-90","CJ-ORGAN"]
strip=Image.new('RGBA',(FW,FH*len(names)))
for i,nm in enumerate(names):
    im=Image.new('RGBA',(FW*S,FH*S),RC(0,0,0,0)); d=ImageDraw.Draw(im)
    d.rounded_rectangle([0,0,FW*S-1,FH*S-1],radius=8*S,fill=RC(24,14,4,255))
    # glow
    glow=Image.new('RGBA',im.size,RC(0,0,0,0)); gd=ImageDraw.Draw(glow)
    f=font(FB,34 if len(nm)>8 else 40); gd.text((FW*S/2,FH*S/2-6*S),nm,font=f,fill=RC(255,160,0,255),anchor="mm")
    g=glow.filter(ImageFilter.GaussianBlur(7*S)); im=Image.alpha_composite(im,g); d=ImageDraw.Draw(im)
    d.text((FW*S/2,FH*S/2-6*S),nm,font=f,fill=RC(255,200,70,255),anchor="mm")
    d.text((FW*S/2,FH*S-12*S),"ENGINE %d / 7"%(i+1),font=font(FR,12),fill=RC(190,120,40,255),anchor="mm")
    for y in range(0,FH*S,3*S): d.line([0,y,FW*S,y],fill=RC(0,0,0,70),width=S)     # scanlines
    strip.paste(im.resize((FW,FH),Image.LANCZOS),(0,FH*i))
strip.save(OUT+'engine_strip.png')
print('ok')
