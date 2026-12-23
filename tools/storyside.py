"""More moves for tools/storybot.py plans, for what lies beside the story: a plan that says `import storyhelp, storyside` has them as methods
of `s`: world (Select a World from a save point's menu), layer, boss, saveroom (Olympus Coliseum's layers), shooter (a shooter stage), inner (a
fight kept to the target's inner side), result (a Score Attack's score), chat (talk, Yes to a question), hiddenportal, shop (a system sector's
rewards: s.rows are the rows to buy), G2 (a door by the room it leads to), avatar (a floor of the Avatar Sector). olympus5 to olympus9, score5,
quest3 to quest16 and avatar7 to avatar10 were made with it."""
import math
import sys

import roomscript

sb = sys.modules["__main__"]
S = sb.S
Stop = sb.Stop


def cands(room, area=400):
    """a layer's blox that may hide the way out, and every blox: {index: (place, actor, mode)}"""
    c, b = [], {}
    for _, code in roomscript.events(roomscript.script(area, room)):
        for l in roomscript.listing(code):
            p = l.split()
            if p[1] == "07:06":
                c = [int(x) for x in p[5:5 + int(p[4])]]
            if p[1] == "08:01":
                b[int(p[3])] = tuple(map(float, p[6:9])), int(p[4]), int(p[9])
    return c, b


def battle(s,n=30000):
    e=s.frame+n
    while s.frame<e:
        s.state()
        if s.fld==4 and s.room not in s.hubs:
            s.hold(20); s.state()
            if s.fld==4: return True
            continue
        if s.q: s.answer()
        s.hold(4,'A'); s.hold(12)
    raise Stop('battle without end')
S.battle=battle
def enemies(s):
    o=s.state()
    return sorted({tuple(map(float,l.split()[2:5])) for l in o if l.startswith('STG') and int(l.split()[5],16)})
S.enemies=enemies
def world(s,left,down,extra=0,pre=0):
    """from the save point's menu: Select a World, LEFT presses, the choice, Yes"""
    s.hold(4,'A'); s.hold(120); s.hold(4,'DOWN'); s.hold(40); s.hold(4,'A'); s.hold(300)
    if pre: s.shot('The sensor level has increased')
    for i in range(pre): s.hold(4,'A'); s.hold(100)
    for i in range(left): s.hold(4,'LEFT'); s.hold(100)
    for i in range(down): s.hold(4,'DOWN'); s.hold(60)
    s.shot('Select a World')
    for i in range(extra): s.hold(4,'A'); s.hold(100)
    s.hold(4,'A'); s.hold(100); s.hold(4,'LEFT'); s.hold(60); s.hold(4,'A')
S.world=world
def h(s,x,z,y):
    fl=[float(l.split()[3]) for l in s.ask('probe %g %g %g %g %g 1'%(x,x,z,z,y)) if l.startswith('FLR')]
    return fl[0] if fl else -1
S.h=h
def there(s,p): return s.h(p[0],p[2],p[1]+1.9)>p[1]+1
S.there=there
def strike(s,p,tries=8):
    """stand beside the blox at p on a free side and strike it: is it gone?"""
    if not s.there(p): return True
    x,y,z=p; r=None
    for dx,dz in((0,1),(1,0),(0,-1),(-1,0)):
        px,pz=x+dx*1.45,z+dz*1.45
        f=s.h(px,pz,y+1)
        if f<y-1.7 or f>y+.6: continue
        s.warp(px,f+.1,pz,11); s.state()
        if s.fld!=4: s.battle(); continue
        s.hold(3,s.key(-dx,-dz)); r=False
        for t in range(tries):
            s.hold(4,'A'); s.hold(14); s.state()
            if s.fld!=4: s.battle(); break
            if not s.there(p): return True
        return False
    return r
S.strike=strike
def layer(s,n=60,area=400):
    """an Olympus layer: enemies and bug blox until the blox over the way out breaks, then the way out"""
    room=s.room; c,b=cands(room,area); w=s.bits(0x3791,10); P=b[w][0]
    s.say('LAYER',room,'way out under',w,b[w],'of',c,'enemies',len(s.enemies()))
    s.shot('Layer %02d'%room)
    bad=set()
    def top(): return s.h(P[0],P[2],P[1]+1.9)
    def ob():
        for l in s.state():
            p=l.split()
            if l.startswith('OBJ') and p[3]=='1' and abs(float(p[4])-P[0])<.3 and abs(float(p[6])-P[2])<.3: return tuple(map(float,p[4:7]))
    def shut(): e=ob(); return not e or top()>e[1]+.8
    for i in range(n):
        if s.room!=room or not s.fld in(4,41): s.hold(4,'A'); s.settle(); s.say('left by the way',s.room); return
        for j in range(4):
            if not shut(): break
            r=s.strike((P[0],top()-1.5,P[2]),4)
            if not r: break
        if not shut(): break
        if r is None:
            near=sorted([k for k,v in b.items() if k!=w and k not in bad and s.there(v[0])],key=lambda k:math.dist(b[k][0],P))
            for k in near[:12]:
                g=s.strike(b[k][0],3)
                if g is not None: s.say('no side; struck',k,b[k],g); g or bad.add(k); break
        E=s.enemies()
        if s.verbose or i%10==0: s.say(i,'strike',r,'top',top(),'enemies',E[:3],s.pos)
        if E and i%3!=2:
            s.spec('%d:enemy'%(s.frame+1)); s.hold(11)
            for j in range(12):
                s.state()
                if s.fld!=4: s.battle(); s.say('battle won; enemies left',len(s.enemies())); break
                s.hold(4,'A'); s.hold(8)
            continue
        # no enemies: the blox that are bugs
        q=[k for k,v in b.items() if k not in bad and k!=w and s.there(v[0])]
        if not q: s.say('nothing left to break'); break
        for k in q:
            bad.add(k); g=s.strike(b[k][0],3)
            if g: s.say('broke',k,b[k])
            if len(bad)%12==0: break
    s.say('objects',[l[:40] for l in s.state() if l.startswith('OBJ') and 'type 5' not in l],'floor',s.h(P[0],P[2],P[1]+1.9),s.h(P[0],P[2],P[1]+4))
    e=not shut() and ob(); s.say('way out',e)
    if not e: s.look(); raise Stop('no way out')
    s.hold(60)
    s.leave(e,room)
S.layer=layer
def leave(s,e,room):
    s.state()
    for k in range(5):
        if s.fld==41: s.battle()
        s.warp(e[0],e[1]+.2,e[2]); s.hold(10); s.state()
        if s.fld==4 and s.pos and math.dist(s.pos,e)<1: break
    s.q=0
    for i in range(300):
        s.hold(4,'A'); s.hold(36)
        if i%12==11 and s.room==room:
            s.state()
            if s.fld==41: s.battle(); s.say('fought on the way out')
            i<12 or s.say('still here',s.pos,s.fld,'exit',e)
            if s.fld==4: s.warp(e[0],e[1]+.2,e[2])
            if i>60: s.shot('stuck'); raise Stop('way out does not work')
        if s.q: s.answer()
        if i==14: s.shot("Layer %02d's review"%room)
        s.state()
        if s.room not in s.hubs and s.room!=room and s.fld==4: break
    s.settle(); s.say('in room',s.room,'step',s.step)
S.leave=leave
_st=S.state
def state(s,mesh=False):
    o=_st(s,mesh)
    if s.fld==4 and s.room not in s.hubs and not any(l.startswith('POS') for l in o): s.fld=41
    return o
S.state=state
def saveroom(s):
    room=s.room; s.settle(); s.leave((0,.1,-2.5),room)
S.saveroom=saveroom
def head(s):
    """Olympus's Replay Episode to Phil's question, 30 layers"""
    s.title(); s.hold(66); s.world(5,1); s.q=0
    s.mash(3000,free=True)
    s.gate(1); s.mash(3000,lambda:s.room==71); s.mash(3000,free=True); s.gate(1); s.settle(); s.q=0
    s.warp(0,.1,-1.6); s.hold(8,'UP')
    for i in range(200):
        s.hold(4,'A'); s.hold(36)
        if s.q: break
    s.q=0; s.hold(60); s.hold(4,'DOWN'); s.hold(40); s.hold(4,'DOWN'); s.hold(40); s.shot('30 layers')
    s.hold(4,'A'); s.hold(36)
    s.settle(); s.say('388a',s.bits(0x388a,2))
S.head=head
def ua(s,n,until):
    """UP and A by turns (a scene with a choice) until until()"""
    e=s.frame+n
    while s.frame<e:
        s.hold(4,'UP'); s.hold(16); s.hold(4,'A'); s.hold(16); s.state()
        if s.fld==41: s.battle()
        if until(): return True
    s.say('ua: no end',s.room,s.step,s.pos,s.fld)
S.ua=ua
def layer4(s):
    """Cloud's question and the battle beside him"""
    s.warp(-11,.3,-18.5); s.story(2500); s.warp(-20.5,.3,-14); s.story(1500)
    s.shot('Layer 04')
    s.warp(-20,.3,20); s.ua(3000,lambda:s.room==98); s.ua(6000,lambda:s.room!=98 and s.fld==4); s.say('cloud',s.room,s.step,s.pos)
    s.story(6000); s.say('after cloud',s.room,s.step,s.pos)
    s.warp(0,.3,-24.5); s.ua(4000,lambda:s.room==90 or s.room==98); s.ua(6000,lambda:s.room not in(4,98) and s.fld==4); s.settle(); s.say('in room',s.room,s.step)
S.layer4=layer4
def layer5(s):
    """Cerberus and Hades"""
    s.shot('Layer 05')
    s.warp(0,.3,28); s.story(1100,still=40); s.say('5a',s.room,s.step,s.pos)
    s.warp(0,.5,-5.8); s.story(20000,until=lambda:(s.step or 0)>=16 and s.room==5 and s.fld==4 and s.on.get(52,1)); s.settle(); s.say('5b',s.room,s.step,s.pos,s.fld)
    s.shot('Hades beaten')
    s.leave((0,5.0,-28.8),5)
S.layer5=layer5
def boss(s,room,end,step):
    """a boss layer: the door, the bridge's fight, on until the story's step, the way out behind"""
    s.shot('Layer %02d'%room)
    s.warp(0,.3,28); s.story(1100,still=40); s.say('door',s.room,s.step,s.pos)
    s.warp(0,.3,-11); s.hold(200); s.shot('Layer %02d: the boss'%room)
    n=[0]
    def pic():
        o=s.state()
        if n[0]<3 and s.fld==4 and any(l.startswith('TGT') and 'boss 1' in l for l in o): n[0]+=1; s.shot('Layer %02d: the fight'%room)
    s.story(30000,until=lambda:pic() or (s.step or 0)>=step and s.room==room and s.fld==4); s.settle(); s.say('boss beaten',s.room,s.step,s.pos)
    s.shot('Layer %02d after the boss'%room)
    s.leave((0,5.0,-28.8),room)
S.boss=boss
def shooter(s,room,n=60000,lab='The shooter stage'):
    """a shooter stage: Sora moves in line with the nearest target and shoots, until the room is left"""
    e=s.frame+n; nx=0; i=0
    while s.frame<e and s.room==room:
        o=s.state()
        if s.frame>nx: nx=s.frame+1500; s.shot(lab); s.say(s.fld,s.pos,[l[:50] for l in o if l.startswith('TGT')][:3])
        t=[tuple(map(float,l.split()[2:5])) for l in o if l.startswith('TGT')]
        k=''
        if t and s.pos:
            g=min(t,key=lambda q:math.dist(q,s.pos)); dx=g[0]-s.pos[0]; dz=g[2]-s.pos[2]
            k='RIGHT+' if dx>.4 else 'LEFT+' if dx<-.4 else ''
        i+=1
        if not k and i%40<8: k=('UP+','DOWN+')[i//40%2]
        s.hold(4,k+'A'); s.hold(4,k[:-1] or '-')
    s.say('left the stage',s.room,s.step)
S.shooter=shooter
def inner(s,n,until,d=1.5,keys='A'):
    """fight from the target's side that faces the middle of the room, until until()"""
    e=s.frame+n
    while s.frame<e:
        o=s.state()
        if until(): return True
        t=[tuple(map(float,l.split()[2:5])) for l in o if l.startswith('TGT') and 'locked 0' in l]
        if s.fld==4 and t and s.pos:
            q=min(t,key=lambda q:math.dist(q,s.pos)); r=math.hypot(q[0],q[2]) or 1
            f=s.h(q[0]*(1-d/r),q[2]*(1-d/r),q[1]+1.5)
            if math.dist(q[::2],s.pos[::2])>2.2 or s.pos[1]<-1: s.warp(q[0]*(1-d/r),max(f,0)+.2,q[2]*(1-d/r),6); s.state()
            if s.pos: s.hold(3,s.key(q[0]-s.pos[0],q[2]-s.pos[2]) or '-')
            for i in range(4): s.hold(4,keys); s.hold(10)
        else: s.hold(4,'A'); s.hold(16)
    s.say('inner: no end')
S.inner=inner
_scr=S.scr
def scr(s,p):
    if p[3]=='01:3f': s.res=1
    _scr(s,p)
S.scr=scr; S.res=0
def result(s,lab):
    """the results of a Score Attack: wait for the score, a picture, A"""
    if not s.res: return False
    for i in range(12):
        s.hold(50)
    s.shot(lab); s.hold(4,'A'); s.hold(90); s.res=0; return True
S.result=result
def back(s):
    """Select a World: return to the main story, and a save"""
    s.hold(200); s.hold(4,'B'); s.hold(90); s.shot('Select a World')
    s.hold(4,'A'); s.hold(100); s.hold(4,'LEFT'); s.hold(60); s.hold(4,'A'); s.hold(300); s.settle(); s.say('back',s.room,s.pos); s.savehere()
S.back=back
def chat(s,x,y,z,n=14,lab='talk',sides=((0,1),(1,0),(-1,0),(0,-1)),d=1.2):
    """talk to someone, a picture at the first lines; Yes to a question; until free"""
    for a,b,D in [(a,b,D) for D in (d,d*.7,d*1.4) for a,b in sides]:
        px,pz=x+a*D,z+b*D; f=s.h(px,pz,y+1)
        if not -2.6<f-y<1.2: continue
        s.q=0; s.talk(x,z,y=f+.1,side=(a,b),d=D); s.hold(30); s.state()
        if s.fld!=4: break
        s.state(); s.hold(6,s.key(-a,-b)); s.hold(12); s.hold(4,'A'); s.hold(40); s.state()
        if s.fld!=4: break
    else: s.say('nobody answers',(x,y,z)); return False
    s.shot(lab)
    for i in range(n*6):
        s.state()
        if s.fld==4: break
        if s.q: s.hold(200); s.shot(lab+': the question'); s.answer(); s.hold(60); s.shot(lab+', after the answer')
        s.hold(4,'A'); s.hold(56)
    s.hold(30); s.say('talked',lab,s.pos,s.fld); return True
S.chat=chat
def shop(s):
    """the rewards of a system sector: the rows of s.rows, then the points for munny until the field is back"""
    s.shot('Rewards'); s.hold(4,'A'); s.hold(196)
    for r in s.rows:
        for i in range(r): s.hold(4,'DOWN'); s.hold(30)
        s.shot('Rewards: row %d'%r); s.hold(4,'A'); s.hold(76); s.hold(4,'LEFT'); s.hold(36); s.hold(4,'A'); s.hold(200); s.state(); s.shot('Redeemed'); s.say('bought row',r,s.fld)
        if s.fld!=5: s.settle(); return
    for i in range(8):
        s.hold(4,'UP'); s.hold(56); s.hold(4,'A'); s.hold(76); s.hold(4,'LEFT'); s.hold(36); s.hold(4,'A'); s.hold(116); s.state(); s.shot('The points for munny')
        if s.fld!=5: break
        s.hold(4,'A'); s.hold(196); s.state()
        if s.fld!=5: break
    s.q=0; s.say('rewards done',s.fld,s.room,s.pos)
S.rewards=shop; S.rows=()
def hiddenportal(s,skip=(),lab='A hidden backdoor'):
    """a backdoor of the room (two objects at one place), Yes: into its sector"""
    s.state(); from_=s.room
    for p in s.findportal():
        if any(math.dist(p,k)<1.5 for k in skip): continue
        for d in range(2):
            s.chat(*p,lab=lab); s.settle()
            if s.room!=from_: s.say('in the sector of',p); return p
    raise Stop('no hidden portal')
S.hiddenportal=hiddenportal
def G2(s,g,ds=(1.6,1.0,2.4),ups=(2.0,1.0,.2,3.0)):
    """through the door that leads to room g: the right floor height is tried, Sora must arrive"""
    for up in ups:
        for d in ds[:1]:
            s.state(True); s.state(True); o=s.doors.open()
            if g not in o: raise Stop('no way to %s: %s'%(g,o))
            c,m=o[g]; x,z=c[0]+m[0]*d,c[2]+m[1]*d; f=s.h(x,z,c[1]+up)
            if f<c[1]-12: continue
            s.warp(x,f+.2,z,16); s.state(); s.room=None
            for i in range(14):
                if s.fld!=4: break
                s.hold(10,s.key(-m[0],-m[1])); s.state()
            if s.fld!=4: s.arrive(); s.settle(); s.say('room',s.room or g,s.pos); s.room=s.room or g; return
    raise Stop('door does not open')
S.G=G2; S.G2=G2
def hubdoor(s,x,z,room=None):
    """Riku's data: a door of the hub, by its light, into whatever room it leads to"""
    r=math.hypot(x,z); was=s.room; s.q=0
    for d in (1.3,.9,1.8,2.2,2.6):
        s.talk(x,z,side=(-x/r,-z/r),d=d); s.mash(300,lambda:s.room!=was)
        if s.room!=was: break
    else: raise Stop('no door')
    s.mash(4000,lambda:s.room not in (40,was)); s.settle(); s.say('in',s.room,s.pos)
S.hubdoor2=hubdoor
_spec=S.spec
S.sig=None; S.sigf=0; S.turn=0
def spec(s,w):
    """as before, but an enemy that the usual warp does not get at is tried from every side, on foot and in the air"""
    if w.endswith(':enemy'):
        t=[l.split() for l in s.state() if l.startswith('TGT') and 'locked 0' in l]
        sig=sum(int(p[6].split('/')[0]) for p in t)
        if sig!=s.sig: s.sig=sig; s.sigf=s.frame; s.turn=0
        elif s.frame-s.sigf>200 and t and s.pos:
            q=min((tuple(map(float,p[2:5])) for p in t),key=lambda q:math.dist(q,s.pos))
            a=s.turn*math.pi/4; r=(1.0,1.6,.6)[s.turn//8%3]; s.turn+=1
            x,z=q[0]+r*math.cos(a),q[2]+r*math.sin(a); f=s.h(x,z,q[1]+1.2)
            if f>-1 and f>q[1]-4:
                s.warp(x,max(f,q[1]-1.2)+.1,z,4); s.state()
                k=s.key(q[0]-x,q[2]-z) or 'UP'
                s.hold(3,k)
                if q[1]-f>.8: s.hold(8,'B'); s.hold(4)
                for i in range(3): s.hold(4,'A'); s.hold(8)
                return
    _spec(s,w)
S.spec=spec
def gface(s,c,m,d=1.6,n=300):
    for d,off in ((d,0),(1.0,0),(1.6,.7),(1.6,-.7),(.8,.7),(.8,-.7),(2.4,0)):
        x,z=c[0]+m[0]*d+m[1]*off,c[2]+m[1]*d-m[0]*off; f=s.h(x,z,c[1]+1)
        if f<c[1]-4: f=c[1]
        s.warp(x,f+.3,z); s.room=None
        for i in range(12):
            s.state()
            if s.fld!=4: s.arrive(); return
            s.hold(10,s.key(-m[0],-m[1]))
    s.say('door shut',c,m,s.pos)
S.gface=gface
def avatar(s,down,lab):
    """the title's Avatar Menu, slot 1, the Avatar Sector's list, down floors, in"""
    s.hold(1660-s.frame); s.hold(5,'DOWN'); s.until(1700); s.hold(6,'A'); s.until(2000); s.hold(4,'A'); s.until(2100); s.hold(4,'LEFT'); s.until(2140); s.hold(4,'A')
    s.until(2400); s.hold(4,'DOWN'); s.until(2450); s.hold(4,'A'); s.until(2700); s.hold(4,'A'); s.until(2790)
    for i in range(down): s.hold(3,'DOWN'); s.hold(5)
    s.hold(60); s.shot(lab+' in the list')
    s.hold(4,'A'); s.hold(60); s.hold(4,'LEFT'); s.hold(30); s.hold(4,'A'); s.hold(120)
    for i in range(20):
        s.state(); s.say(s.fld,s.pos)
        if s.fld==4 and s.pos: break
        s.hold(4,'A'); s.hold(60)
S.avatar=avatar
