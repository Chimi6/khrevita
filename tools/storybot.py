#!/usr/bin/env python3
"""Drive a live session (KHR_LIVE) from a short plan and write what it did as an ordinary input script.

    tools/container.sh run python3 tools/storybot.py PLAN.py

A plan is Python run with `s` (class S) in scope; its text holds a line SAVE='name.sav' (a file of build/saves), an optional
HEAD='...' (the script's comment) and an optional line ENV={...} (more switches). `s.title()` loads slot 1; then for example
s.gate(14) (a door by number), s.gface(centre, normal) (a door by its face), s.tg(9) (onto range trigger 9), s.talk(x, z),
s.yes() (A until a question, then Yes), s.portal(x, z), s.sector() (clears system sector floors with warps), s.story(n, until)
(A through events, warps to enemies), s.settle() (until Sora is free), s.shot(label), s.savehere() (the save point) and s.look().
It writes build/story/<plan>.txt, .sav and log.txt. A warp is a KHR_TELEPORT line and plays the same in the script; still, replay the
script from the same save and compare the saves before it is checked in. Not fair play: the scripts' cheats are on."""
import math
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import floorbot  # noqa: E402
import khrun  # noqa: E402

R = khrun.REPO


class Stop(Exception):
    pass


class S:
    def __init__(s,save,env=None,quiet=False,work=None,build='build/linux/khrevita'):
        work=Path(work or R/'build/story'); s.dump=work/'dump'
        s.d=work/'run'; s.d.mkdir(parents=True,exist_ok=True)
        s.sav=s.d/('r%d.sav'%os.getpid()); shutil.copyfile(save,s.sav)
        s.log=open(work/'log.txt','w',buffering=1<<16)
        s.steps=[];s.warps=[];s.shots=[];s.env={"KHR_CHEAT":"god,strong","KHR_TRACE_PLAYER":"10"};s.env.update(env or {})
        s.doors=getattr(s,'doors',None) or floorbot.Doors();s.trig={};s.on={};s.step=None;s.room=None;s.names={};s.frame=0;s.pos=None;s.up=None;s.play=0;s.fld=None;s.ev=[]
        s.moved=0;s.patience=5;s.fightmax=2500;s.fkeys='A';s.verbose=0;s.q=0;s.hubs=(40,97,98,99,95,96);s.saves=0;s.tgt=[];s.obj=[]
        e=dict(os.environ,KHR_HEADLESS="1",KHR_LIVE="1",KHR_SAVE=str(s.sav),KHR_DUMP_DIR=str(s.dump),KHR_TRACE_TRIGGERS="1",KHR_TRACE_SCRIPT="1",**s.env)
        s.dump.mkdir(exist_ok=True)
        s.p=subprocess.Popen([str(R/build),str(khrun.rom_path())],cwd=R,env=e,stdin=subprocess.PIPE,stderr=subprocess.PIPE,stdout=subprocess.DEVNULL,text=True,errors='replace',bufsize=1<<20)
        s.wait()
    def say(s,*a): print('%6d'%s.frame,*a,flush=True)
    def wait(s):
        out=[]; last=None
        s.tgt_new=[]; s.obj_new=[]
        while True:
            l=s.p.stderr.readline()
            if not l: s.log.flush(); raise Stop('GAME STOPPED at %d exit %s'%(s.frame,s.p.wait()))
            if l.startswith('LIVE '):
                s.frame=int(l.split()[1]); return out
            if l.startswith('SCR'):
                p=l.split(); key=(p[3],tuple(p[5:]))
                if key!=last: s.log.write(l)
                last=key
                s.scr(p); continue
            if l.startswith('TRG'):
                p=l.split(); i=int(p[2],16); s.on[i]=int(p[8]); 
                nm=p[11] if len(p)>11 else ''
                st=(p[6],p[8],p[10],nm)
                if s.names.get(i)!=st: s.ev.append('TRG %d %s fired%s on%s set%s'%(i,nm,p[6],p[8],p[10]))
                s.names[i]=st; continue
            if not l.startswith(('FLR','MFC')): s.log.write(l)
            if l.startswith('POS'):
                p=l.split()
                try: n=tuple(map(float,p[2:5]))
                except ValueError: continue  # a sanitizer's report broke into the line
                s.pos=n; s.posf=int(p[1])
                if len(p)>6: s.up=(float(p[6]),float(p[7]))
            elif l.startswith('FLD'): s.fld=int(l.split()[1])
            elif l.startswith(('khrevita','SIG','stub')): ('GL' in l or 'program' in l or 'wrote' in l or s.frame<2) or s.say(l.strip()[:200])
            out.append(l.rstrip())
    def scr(s,p):
        f=p[1]; c=p[3]; w=[int(x,16) for x in p[5:]]
        v=[w[i+1] for i in range(0,len(w)-1,2)]
        if c=='02:01': s.room=v[0]; s.trig={}; s.on={}; s.names={}; print('%6s AREA room %s door %s'%(f,v[0],v[1:]),flush=True)
        elif c=='02:06':
            x=[(a-(1<<32) if a>>31 else a)/4096 for a in v[3:6]]; s.trig[v[1]]=(x,v[6],[a/4096 for a in v[7:10]])
        elif c=='00:00' and w and ' '.join(p[5:7]).find('3300')>=0: s.step=v[-1]; print('%6s STEP %d'%(f,v[-1]),flush=True)
        elif c=='01:34': s.q=1
        elif c=='02:0b': s.play+=1; pass
        elif c=='02:38': s.room=None; s.world=v[0]; print('%6s WORLD %s'%(f,v),flush=True)
        elif c in('02:40','02:2a','02:38','02:16','02:20','02:43'): print('%6s %s %s'%(f,c,[hex(a) for a in v]),flush=True)
    def events(s):
        if len(s.ev)>3: s.say('TRG', '; '.join(re.sub(r'^TRG | set1|fired0 on0','',e) for e in s.ev))
        else:
            for e in s.ev: s.say(e)
        s.ev=[]
    def ask(s,c):
        try: s.p.stdin.write(c+'\n'); s.p.stdin.flush()
        except OSError: pass
        return s.wait()
    def hold(s,n,k='-'):
        if k!='-': s.steps.append((s.frame,n,k))
        r=s.ask('hold %d %s'%(n,k)); s.events(); return r
    def state(s,mesh=False):
        o=s.ask('state mesh' if mesh else 'state'); s.doors.read(o); return o
    def until(s,f): 
        if f>s.frame: s.hold(f-s.frame)
    def key(s,dx,dz): return floorbot.Bot.key(type('X',(),{'now':type('Y',(),{'up':s.up})})(),dx,dz)
    def warp(s,x,y,z,settle=20):
        w='%d:%g,%g,%g'%(s.frame+1,x,y,z); s.warps.append(w); s.ask('teleport '+w); s.hold(settle)
    def spec(s,w): s.warps.append(w); s.ask('teleport '+w)
    def shot(s,label): 
        s.shots.append((s.frame,label)); s.ask('dump'); s.hold(2)
    def title(s):
        s.hold(1700-s.frame); s.hold(6,'A'); s.until(2000); s.hold(4,'A'); s.until(2100); s.hold(4,'LEFT'); s.until(2140); s.hold(4,'A'); s.until(2380); s.state(True)
        s.say('start',s.pos,'fld',s.fld)
    def can(s):
        """does Sora move? tries each way"""
        s.state()
        if s.fld!=4 or not s.pos: return False
        a=s.pos
        for k in('DOWN','LEFT','UP','RIGHT'):
            s.hold(16,k); s.state()
            if s.pos and math.dist(a,s.pos)>0.3 and s.fld==4: return True
        return False
    def mash(s,n=3000,until=None,keys='A',per=40,free=False,every=10,hit=None):
        """press A till until() or Sora moves (free)"""
        e=s.frame+n;i=0
        while s.frame<e:
            if s.q: s.answer()
            s.hold(4,keys); s.hold(per-4); i+=1
            if until and until(): return True
            if free and i%every==0 and s.can(): return True
        return False
    def walk(s,k,n,until=None):
        for i in range(n//10):
            s.hold(10,k)
            if until and until(): return True
    def gate(s,g,y=0.3,d=1.6,n=400,wait=1500,back=0):
        """through door g (its number): warp before it, walk into it, wait for the next field"""
        s.state(True); nm='gate%02d'%g
        f=[(c,m) for ids,c,m in s.doors.faces if s.doors.names.get(ids[0]) and s.doors.names[ids[0]][0]==nm]
        if not f: raise Stop('no '+nm)
        c,m=f[0]
        s.warp(c[0]+m[0]*d,y,c[2]+m[1]*d)
        s.room=None
        for i in range(n//10):
            s.state()
            if s.fld!=4: break
            s.hold(10,s.key(-m[0],-m[1]))
        else: s.look(); raise Stop('door does not open')
        s.arrive(wait); s.say('through',nm,'at',s.pos,'fld',s.fld)
    def arrive(s,wait=1500):
        e=s.frame+wait
        while s.frame<e:
            s.hold(20); s.state()
            if s.fld==4: break
        s.hold(60); s.state(True)
    def story(s,n=12000,until=None,fight=True,per=40,still=6):
        """mash A, warp to enemies in a running field, until until() or Sora is free with nobody to fight"""
        e=s.frame+n; i=0; w=0; quiet=0
        while s.frame<e:
            if s.q: s.answer()
            o=s.state()
            if until and until(): return True
            t=[l for l in o if l.startswith('TGT') and 'locked 0' in l]
            if s.fld==4 and t and fight and s.frame>=w:
                s.spec('%d:fight'%(s.frame+1)); w=s.frame+200
            for j in range(3): s.hold(4,'START' if s.room==97 and j==0 else 'A'); s.hold(per-4)
            i+=1
            if s.fld==4 and not t: quiet+=1
            else: quiet=0
            if quiet>=still:
                quiet=0
                if s.can(): return True
        return False
    def look(s,mesh=True):
        o=s.state(mesh); s.say('POS',s.pos,'up',s.up,'fld',s.fld,'step',s.step,'room',s.room)
        for l in o:
            if l.startswith(('TGT','OBJ','SEC')+(('ACT','SPW') if s.verbose else ())): print('   ',l)
        if mesh:
            for ids,c,n in s.doors.faces:
                e=s.doors.names.get(ids[0]); e and e[0] and 'col_wall' not in e[0] and 'nohit' not in e[0] and print('    ',e[0],c,n,e[1][0],e[2])
        for i,t in s.trig.items(): i in s.names and print('    trig',i,s.names.get(i),t[0])
    def tg(s,i,settle=20,dy=0.3):
        t=s.trig[i][0]; s.warp(t[0],t[1]+dy,t[2],settle)
    def write(s,name,head,work=None):
        out=['# '+l for l in head.strip().splitlines()]
        out.append('# env '+' '.join('%s=%s'%k for k in s.env.items()))
        out+=['# env KHR_TELEPORT='+w for w in s.warps]
        j=[]
        for f,n,k in s.steps:
            if j and j[-1][2]==k and j[-1][0]+j[-1][1]==f: j[-1][1]+=n
            else: j.append([f,n,k])
        # periodic runs
        i=0
        while i<len(j):
            f,n,k=j[i]; m=i+1
            if m<len(j) and j[m][1:]==[n,k]:
                d=j[m][0]-f
                while m<len(j) and j[m][1:]==[n,k] and j[m][0]==j[m-1][0]+d: m+=1
            if m-i>=3: out.append('%d-%d/%d*%d %s'%(f,j[m-1][0]+n-1,d,n,k)); i=m
            else: out.append('%d-%d %s'%(f,f+n-1,k) if n>1 else '%d %s'%(f,k)); i+=1
        out+=['# shot %d %s'%x for x in s.shots]
        (Path(work or R/'build/story')/(name+'.txt')).write_text('\n'.join(out)+'\n')
    def savehere(s,x=None):
        """on a save point: the menu, slot 1, Yes"""
        s.settle(600)
        if not x:
            o=[l.split() for l in s.state() if l.startswith('OBJ') and ' type 2 ' in l]
            for p in o: s.say('save point?',p)
            x=tuple(map(float,o[0][4:7])) if o else None
        if x:
            s.warp(x[0],x[1],x[2]+1.2); s.state(); s.hold(10,s.key(0,-1)); s.hold(40)
        n=s.saved()
        for i in range(4):
            s.hold(4,'A'); s.hold(56); s.state()
            if s.fld!=4: break
        s.hold(4,'A'); s.hold(56); s.hold(4,'A'); s.hold(56); s.hold(4,'LEFT'); s.hold(36); s.hold(4,'A'); s.hold(116); s.shot('Save complete'); s.hold(60)
        s.say('SAVED' if s.saved()!=n else 'NOT SAVED')
    def saved(s): return s.sav.read_bytes()
    def talk(s,x,z,y=0.3,d=1.2,side=(0,1)):
        """stand beside a person and press A"""
        s.warp(x+side[0]*d,y,z+side[1]*d); s.state(); s.hold(8,s.key(-side[0],-side[1])); s.hold(10); s.hold(4,'A'); s.hold(30)
    def acts(s):
        r={}
        for l in s.state():
            if l.startswith('ACT'): p=l.split(); r[int(p[1])]=tuple(map(float,p[2:5]))
        return r
    def hitblox(s,i,until,tries=3):
        """break actor slot i's blox from a free side"""
        a=s.acts()
        if i not in a: return False
        x,y,z=a[i]
        for dx,dz in((0,1),(1,0),(0,-1),(-1,0)):
            px,pz=x+dx*1.45,z+dz*1.45
            if any(k!=i and abs(q[0]-px)<1.1 and abs(q[2]-pz)<1.1 and abs(q[1]-y)<1 for k,q in a.items() if k>2): continue
            fl=[float(l.split()[3]) for l in s.ask('probe %g %g %g %g %g 1'%(px,px,pz,pz,y+1)) if l.startswith('FLR')]
            if not fl or fl[0]<y-1.6 or fl[0]>y+.5: continue
            s.warp(px,y+.1,pz,11); s.state(); s.hold(3,s.key(-dx,-dz))
            for t in range(tries): s.hold(4,'A'); s.hold(14)
            if until(): return True
            return False
        s.say('no side for',i,(x,y,z)); return False
    def settle(s,n=6000):
        """A until the field runs with no event, twice in a row"""
        e=s.frame+n; ok=0
        while s.frame<e:
            if s.q: s.answer()
            s.state()
            ok=ok+1 if s.fld==4 and s.room not in s.hubs else 0
            if ok>=2: return True
            s.hold(4,'A' if s.fld!=4 or s.room in s.hubs else '-'); s.hold(26)
        return False
    def portal(s,x,z,y=0.3,side=(0.7,1)):
        """a strange portal: Examine, Yes"""
        s.talk(x,z,y=y,side=side); s.hold(106); s.hold(4,'A'); s.hold(76); s.hold(4,'A'); s.hold(116); s.hold(4,'UP'); s.hold(26); s.hold(4,'A'); s.hold(100)
    def lk(s):
        o=s.state(True); s.L=floorbot.Look(o)
        for l in o:
            if l.startswith('SEC'): s.last=eval(l.split()[4].replace('/','>='))
        return s.L
    def sector(s,floors=9,limit=9000,shots=True):
        """clear system sector floors with warps; ends when the field is no sector's any more"""
        for f in range(floors):
            e=s.frame+3000
            while s.frame<e:
                L=s.lk()
                if L.total and s.fld==4: break
                if s.fld==5 and f and waslast: s.rewards(); return
                s.hold(4,'A'); s.hold(36)
            else: s.say('no floor'); return
            s.hold(60); L=s.lk(); s.say('floor',L.level,'bugs %d/%d'%(L.done,L.total),'room',L.room,'terminal',L.terminal,L.bugs,'groups',len(L.groups),[(o[0],o[1]) for o in L.objects])
            if shots: s.shot("System sector, floor %d"%(f+1))
            end=s.frame+limit; seen={}; fought=0; lastdone=(-1,s.frame)
            while s.frame<end:
                L=s.lk()
                if s.verbose>1: s.say('at',s.pos,[(e) for e in L.enemies],[(g['id'],g['state'],g['live'],g['at']) for g in L.groups if g['state']!=7])
                if s.fld!=4 or not L.total: s.hold(4,'A'); s.hold(16); continue
                if L.done!=lastdone[0]: lastdone=(L.done,s.frame); fought=0; s.say('bugs %d/%d'%(L.done,L.total),'room',L.room,L.bugs)
                if L.done>=L.total and L.terminal in(-1,L.room): 
                    T=[o[1] for o in L.objects if o[0]==1]
                    if T: break
                if L.enemies and fought<s.fightmax and L.room in L.bugs:
                    fought+=10*s.patience
                    s.spec('%d:enemy'%(s.frame+1))
                    for i in range(s.patience): s.hold(4,s.fkeys[i%len(s.fkeys)]); s.hold(6)
                    continue
                g=[g for g in L.groups if g['state']!=7 and seen.get((L.room,g['id']),0)<3]
                if g and L.room in L.bugs:
                    g=min(g,key=lambda g:seen.get((L.room,g['id']),0)); seen[(L.room,g['id'])]=seen.get((L.room,g['id']),0)+1
                    a=g['at']; s.warp(a[0],a[1]+.3,a[2],30); s.hold(20); fought=0; continue
                # another room
                if L.room in L.bugs: s.say('left:',[(g['id'],g['state'],g['at'],seen.get((L.room,g['id']))) for g in L.groups],[l for l in s.state() if l.startswith('TGT')])
                for g in L.groups: seen.pop((L.room,g['id']),0)
                want=L.bugs if L.done<L.total else [L.terminal]
                op=s.doors.open(); s.say('room',L.room,'to',want,'doors',op)
                if not op:
                    seen['wait']=seen.get('wait',0)+1; s.hold(200); lastdone=(L.done,s.frame); s.say('waits',s.pos)
                    if seen['wait']<15: continue
                    s.look(); raise Stop('stuck')
                d=lambda k:('d',L.room,k); r=[k for k in op if seen.get(('to',L.room,k)) in want] or sorted(op,key=lambda k:seen.get(d(k),0)); r=r[0]; seen[d(r)]=seen.get(d(r),0)+1
                s.gface(*op[r]); lastdone=(L.done,s.frame); seen[('to',L.room,r)]=s.lk().room
            else: raise Stop('floor not cleared')
            waslast=s.last; s.hold(300); s.say('terminal',T,'last' if waslast else ''); t=T[0]; dx,dz=s.side(t); s.warp(t[0]+1.3*dx,t[1]+.3,t[2]+1.3*dz); s.state(); s.hold(6,s.key(-dx,-dz)); s.hold(14); s.hold(4,'A'); s.hold(110); s.hold(4,'UP'); s.hold(30); s.hold(4,'A'); s.hold(120)
            q=s.frame
            for i in range(6): s.hold(60); s.state()
            s.say('after terminal',s.fld,s.pos)
    def side(s,t):
        """the first side of a terminal with floor at its height"""
        for dx,dz in((0,1),(1,0),(-1,0),(0,-1)):
            f=[float(l.split()[3]) for l in s.ask('probe %g %g %g %g %g 1'%((t[0]+1.3*dx,)*2+(t[2]+1.3*dz,)*2+(t[1]+.8,))) if l.startswith('FLR')]
            if f and abs(f[0]-t[1])<.4: return dx,dz
        return 0,1
    def gface(s,c,m,d=1.6,n=300):
        y=[float(l.split()[3]) for l in s.ask('probe %g %g %g %g %g 1'%((c[0]+m[0]*d,)*2+(c[2]+m[1]*d,)*2+(c[1]+1,))) if l.startswith('FLR')]
        s.warp(c[0]+m[0]*d,(y[0] if y else c[1])+.3,c[2]+m[1]*d)
        s.room=None
        for i in range(n//10):
            s.state()
            if s.fld!=4: break
            s.hold(10,s.key(-m[0],-m[1]))
        s.arrive()
    def rewards(s):
        """the rewards screen: the last entry (the points for munny), Redeem, until the field is back"""
        s.shot('Rewards')
        for i in range(8):
            s.hold(4,'A'); s.hold(196); s.state()
            if s.fld!=5: break
            s.hold(4,'UP'); s.hold(56); s.hold(4,'A'); s.hold(76); s.hold(4,'LEFT'); s.hold(36); s.hold(4,'A'); s.hold(116); s.state()
            if s.fld!=5: break
        s.say('rewards done',s.fld,s.room,s.pos)
    def use(s,x,y,z,side=(0,1),d=1.1,wait=120,yes=True):
        """Examine something, Yes"""
        s.talk(x,z,y=y+.1,side=side,d=d); s.shot('use'); s.hold(wait); s.shot('use2')
        if yes: s.hold(4,'UP'); s.hold(30); s.hold(4,'A'); s.hold(60)
    def answer(s):
        """a question is up: Yes"""
        s.q=0; s.hold(100); s.hold(4,'UP'); s.hold(26); s.hold(4,'A'); s.hold(26); s.say('answered Yes')
    def yes(s,n=1500):
        """A until a question, Yes"""
        s.q=0; e=s.frame+n; s.hold(4,'A'); s.hold(30)
        while not s.q and s.frame<e: s.hold(4,'A'); s.hold(26)
        if s.q: s.answer()
        else: s.say('no question')
    def bits(s,b,w):
        for l in s.ask('bits %x/%d'%(b,w)):
            if l.startswith('BITS'): return int(l.split()[2])
    def quit(s):
        try: s.p.stdin.write('quit\n'); s.p.stdin.flush()
        except OSError: pass
        s.p.wait(); s.log.close()
def main():
    g={'S':S,'math':math,'Stop':Stop}
    src=Path(sys.argv[1]).read_text(); name=Path(sys.argv[1]).stem
    m=re.search(r'^SAVE=(\S+)',src,re.M).group(1).strip("'\"")
    e={}
    mm=re.search(r'^ENV=(.*)$',src,re.M)
    if mm: e=eval(mm.group(1))
    s=S(R/'build/saves'/m,e); g['s']=s
    try: exec(compile(src,name,'exec'),g)
    except Stop as x: print('STOP',x)
    finally:
        try: isinstance(sys.exc_info()[1],Exception) and s.look(False)
        except Exception as x: print(x)
        s.write(name,g.get('HEAD','x')); s.quit(); shutil.copyfile(s.sav,R/'build/story'/(name+'.sav')); s.sav.unlink()

if __name__ == "__main__":
    main()
