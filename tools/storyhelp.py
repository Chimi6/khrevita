"""More moves for tools/storybot.py plans: a plan that says `import storyhelp` has them as methods of `s`: G (a door by the room it
leads to), exb (examine something from any side until session bits show it), hubdoor and dive (Riku's data), backdoor, glide (a side-scrolling
stage in small warps, so that the camera follows; a warp off the camera ends in the bubble), card (Castle Oblivion's door),
person (talk to someone from any side until something happens), scene (a scene with a choice), keys (taps for menus: "A DOWN*3 B")."""
import math,sys; storybot=sys.modules["__main__"]
S=storybot.S; Stop=storybot.Stop
def G(s,g):
    """through the door that leads to room g"""
    s.state(True); s.state(True); o=s.doors.open()
    if g not in o: s.look(); raise Stop('no way to %d: %s'%(g,o))
    s.gface(*o[g]); s.settle(); s.say('room',g,s.pos,'step',s.step)
S.G=G
def D(s): s.state(True); s.state(True); s.say('doors',s.doors.open())
S.D=D
def ob(s,n=24):
    for l in s.state():
        if l.startswith(('OBJ','TGT')) and not ' 0.0 0.0 0.0 ' in l: print('  ',l[:70])
        if l.startswith('ACT') and int(l.split()[1])<n: print('  ',l[:40])
S.ob=ob
def ex(s,x,y,z,side=(0,1),d=1.2,w=60,label=None):
    """examine, A till free"""
    s.talk(x,z,y=y,side=side,d=d); s.hold(w)
    if label: s.shot(label)
    s.settle()
S.ex=ex
def crest(s): s.say('crests',[s.bits(b,2) for b in (0x38bc,0x38be,0x38c0,0x38c2)],s.bits(0x38c5,3))
S.crest=crest
def getcr(s,x,y,z,b,label=None):
    for d in (1.7,1.3,2.2):
        for side in ((0,1),(1,0),(-1,0),(0,-1)):
            s.talk(x,z,y=y,side=side,d=d); s.say('at',s.pos)
            s.hold(60)
            if s.bits(b,2): 
                if label: s.shot(label)
                s.settle(); s.crest(); return True
    raise Stop('no crest')
S.getcr=getcr
def exb(s,x,y,z,b,w,v,label=None,ds=(1.2,.8,1.7),sides=((0,1),(1,0),(-1,0),(0,-1)),up=.6):
    """examine from a side with a floor near y until bits b/w are v"""
    for d in ds:
        for side in sides:
            px,pz=x+side[0]*d,z+side[1]*d
            fl=[float(l.split()[3]) for l in s.ask('probe %g %g %g %g %g 1'%(px,px,pz,pz,y+up)) if l.startswith('FLR')]
            if not fl or abs(fl[0]-y)>1.6: continue
            s.talk(x,z,y=fl[0]+.1,side=side,d=d); s.hold(40)
            if s.bits(b,w)!=v: s.hold(4,s.key(-side[0],-side[1])); s.hold(12); s.hold(4,'A'); s.hold(60)
            if s.bits(b,w)==v:
                s.say('ok at',s.pos,side,d)
                if label: s.shot(label)
                s.settle(); return True
            s.settle()
            if s.bits(b,w)==v: s.say('ok late'); label and s.shot(label); return True
            s.say('not at',s.pos,side,d)
    raise Stop('examine failed')
S.exb=exb
def hubdoor(s,x,z,room):
    """Riku's data: a door of the hub, by its light"""
    r=math.hypot(x,z); s.q=0
    for d in (1.3,.9,1.8,2.2,2.6):
        s.talk(x,z,side=(-x/r,-z/r),d=d); s.mash(300,lambda:s.room in (40,room))
        if s.room in (40,room): break
    else: raise Stop('no door')
    s.mash(4000,lambda:s.room==room); s.settle(); s.say('in',s.room,s.pos)
S.hubdoor=hubdoor
def backdoor(s,x,y,z,sides=((0,1),(1,0),(-1,0),(0,-1)),label=None):
    """examine a strange portal from any side with a floor, Yes, until its sector has begun"""
    for d in (1.2,.8,1.8):
        for a,b in sides:
            px,pz=x+a*d,z+b*d
            fl=[float(l.split()[3]) for l in s.ask('probe %g %g %g %g %g 1'%(px,px,pz,pz,y+.6)) if l.startswith('FLR')]
            if not fl or not -.6<=y-fl[0]<=3: continue
            s.q=0; s.talk(x,z,y=fl[0]+.1,side=(a,b),d=d); s.mash(500,lambda:s.q)
            if s.q:
                if label: s.shot(label)
                s.answer(); s.say('portal from',(a,b),d); return
    raise Stop('no portal')
S.backdoor=backdoor
from collections import Counter
def findportal(s):
    c=Counter(tuple(map(float,l.split()[4:7])) for l in s.state() if l.startswith('OBJ') and ' type 1 ' in l)
    s.say('objects',dict(c)); return [k for k,n in c.items() if n>1]
S.findportal=findportal
def dive(s,x,z,room,label,shots=False,via=()):
    """a door of Riku's data, its portal, its sector, back in the hub"""
    s.hubdoor(x,z,room); s.shot(label)
    for g in via: s.G(g)
    p=s.findportal()
    s.backdoor(*p[0]); s.sector(limit=30000,shots=shots); s.settle(20000); s.say('back',s.room,'step',s.step)
S.dive=dive
def glide(s,pts,step=4,settle=6,up=1.0):
    """a side-scrolling stage: warps in small steps along a line of points, so that the camera follows"""
    x,y=s.pos[0],s.pos[1]
    for X,Y in pts:
        n=max(1,int(math.ceil(math.hypot(X-x,Y-y)/step)))
        for i in range(1,n+1): s.warp(x+(X-x)*i/n,y+(Y-y)*i/n+up,0,settle)
        x,y=X,Y; s.hold(40); s.state(); s.say('glide',(X,Y),s.pos,s.fld)
        if s.fld!=4: return
S.glide=glide
def card(s,label=None,room=None):
    """Castle Oblivion's door: the card shown is used"""
    s.warp(0,.3,-6,30); s.walk('UP',150,lambda:s.state() and s.fld!=4); s.hold(400)
    if label: s.shot(label)
    s.hold(4,'A'); s.hold(60); s.hold(4,'LEFT'); s.hold(36); s.hold(4,'A'); s.hold(100)
S.card=card
def st(s,*bs):
    """print session bits (bit, width)"""
    s.say(' '.join('%x=%s'%(b,s.bits(b,w)) for b,w in bs))
S.st=st
def person(s,x,y,z,want,sides=((0,1),(1,0),(-1,0),(0,-1)),ds=(1.2,.9,1.6),label=None,wait=300):
    """talk to someone from any side until want() (or room 40)"""
    for d in ds:
        for a,b in sides:
            px,pz=x+a*d,z+b*d
            fl=[float(l.split()[3]) for l in s.ask('probe %g %g %g %g %g 1'%(px,px,pz,pz,y+1.0)) if l.startswith('FLR')]
            if not fl or abs(fl[0]-y)>1.6: continue
            s.talk(x,z,y=fl[0]+.1,side=(a,b),d=d)
            if label: s.shot(label); label=None
            if s.mash(wait,want): s.say('talked from',(a,b),d); return True
    raise Stop('nobody answers')
S.person=person
def scene(s,k='UP',shots=0,n=9000,label=None):
    """a scene with a choice: k before each A"""
    e=s.frame+n; i=0
    while s.room==40 and s.frame<e:
        if k: s.hold(4,k); s.hold(16)
        if i<shots: s.shot(label or 'scene %d'%i)
        s.hold(4,'A'); s.hold(26); i+=1
    s.settle(9000)
S.scene=scene

def keys(s,k,wait=36):
    """taps, joined by blanks, NAME*N for N of them, `wait` frames after each: menus"""
    for x in k.split():
        n,_,c=x.partition('*')
        for i in range(int(c or 1)): s.hold(4,n); s.hold(wait)
S.keys=keys
