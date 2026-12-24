"""Draws the bubble and the LiveArea page (our own art, nothing of the game): python3 port/host/vita/art/make.py, needs ImageMagick with librsvg and the Noto fonts."""
import subprocess
from pathlib import Path
import random
random.seed(7)
def rain(op=1.0,cols=(28,62,96,416,450,484)):
    o=''
    for i,x in enumerate(cols):
        for y in range(30,520,34):
            a=op*random.choice([.15,.3,.5,.8]); o+=f'<text x="{x}" y="{y}" font-family="Noto Sans Mono" font-weight="700" font-size="30" text-anchor="middle" fill="#7fd4ff" fill-opacity="{a}">{random.choice("0123456789ABCDEF")}</text>'
    return o
base='''<defs><radialGradient id="g" cx=".42" cy=".3" r=".8"><stop offset="0" stop-color="#3f8dff"/><stop offset=".5" stop-color="#1b3fae"/><stop offset="1" stop-color="#070d33"/></radialGradient>
<linearGradient id="t" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff"/><stop offset="1" stop-color="#a9dcff"/></linearGradient>
<linearGradient id="h" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#ffe27a"/><stop offset="1" stop-color="#ff9d2e"/></linearGradient>
<linearGradient id="s" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff" stop-opacity=".45"/><stop offset="1" stop-color="#fff" stop-opacity="0"/></linearGradient></defs><rect width="512" height="512" fill="url(#g)"/>'''
gloss='<ellipse cx="256" cy="104" rx="190" ry="84" fill="url(#s)"/>'
def T(x,y,sz,t,fill="url(#t)",extra=''):
    a=f'x="{x}" y="{y}" font-family="Noto Sans" font-weight="900" font-size="{sz}" text-anchor="middle" {extra}'
    return f'<text {a} fill="#050a28" fill-opacity=".55" transform="translate(6,8)">{t}</text><text {a} fill="{fill}">{t}</text>'
# pixel heart
H=["01100110","11111111","11111111","11111111","01111110","00111100","00011000"]
def heart(cx,cy,c,drop=True):
    o=''
    for j,r in enumerate(H):
        for i,b in enumerate(r):
            if b=='1':
                x,y=cx+(i-4)*c,cy+(j-3.5)*c
                if drop and (i,j) in ((7,1),(6,0)): x+=c*.9;y-=c*.9
                if drop and (i,j)==(7,2): x+=c*.6
                o+=f'<rect x="{x+1.5}" y="{y+1.5}" width="{c-3}" height="{c-3}" rx="5" fill="{"url(#h)" if False else ("#ffd65c" if j<3 else "#ffb03b")}"/>'
    return o

OUT = Path(__file__).resolve().parents[1] / "sce_sys"


def make(name, w, h, body, dither):
    svg = f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {w} {h}">{body}</svg>'
    (OUT / name).parent.mkdir(parents=True, exist_ok=True)
    size = "128x128" if name == "icon0.png" else f"{w}x{h}"
    subprocess.run(["magick", "svg:-", "-resize", size + "!", "-alpha", "off", "-strip", *(["-dither", "FloydSteinberg"] if dither else ["+dither"]),
                    "-colors", "255", "-type", "Palette", "PNG8:" + str(OUT / name)], input=svg.encode(), check=True)


def sized(w, h):
    return base.replace('width="512" height="512"', f'width="{w}" height="{h}"')


make("icon0.png", 512, 512, base + rain(.8) + heart(250, 262, 40) + gloss, False)
random.seed(11)
make("livearea/contents/bg.png", 840, 500, sized(840, 500) + rain(.6, cols=(24, 58, 92, 748, 782, 816)) + heart(190, 92, 15)
     + T(498, 124, 92, "khReVita")
     + '<text x="420" y="452" font-family="Noto Sans" font-weight="600" font-size="24" fill="#bfe3ff" text-anchor="middle">Start + Select in the game: settings, mods, screens</text>', True)
make("livearea/contents/startup.png", 280, 158, sized(280, 158) + heart(140, 66, 12)
     + '<text x="140" y="142" font-family="Noto Sans" font-weight="900" font-size="24" text-anchor="middle" fill="#fff">Dive in</text>', True)
