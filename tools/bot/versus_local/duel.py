"""duel.py N [options]: a match between two real games through the local server (srv/server.sh), played by two bots, with a report.
N: the pair's number (its own accounts, ports and folder run-dN), so several can run side by side.
  net=60,5,1      each player's link: one way ms, +- ms, % of packets sent again
  hurry[=S]       the clock is written near the end of each period after S seconds of it (20)
  kicks           no goal kept in normal time: goals are written back to 0 - 0 before each period's end, so a shoot-out comes
  goal            the first team is given a goal (written) at the end of the second half: a short match, with no shoot-out
  idle            nobody presses anything (the time limits answer)
  quick           explicit private friendly queue on both clients; requires a fresh run number
  cut=T,D         player B's network is silent D seconds, T seconds after the kick-off
  quit=T          B's game is closed T seconds after the kick-off
  exb=EXE sb=SAVE cb=CART      B's game      win      two windows on :95 and :96      time=S   at most
  rematch=H,H...  after each result, another match asked with the card's buttons (with win), captures in run-dN. H: yes (A asks, B
                  accepts), both (at the same moment), no (B refuses, then asks), gone (A leaves, B asks: the end)
  ie2 ca= cb=     IE2; another language (BEEP, BEEI, BEES) needs its first save, sav/en-ie2-ch01.sav (it, es), made by chapters.copy_save"""
import os,re,signal,subprocess,sys,threading,time
S=os.path.dirname(os.path.abspath(__file__)); E='/home/user/ie-recomp-engine-private'; C='/home/user/chapter-saves'
sys.path[:0]=[E+'/tools/bot',S+'/srv']; os.chdir(S+'/srv'); import drive; from lib import *
n=int(sys.argv[1]); O=dict((a.split('=',1)+[''])[:2] for a in sys.argv[2:]); R=f'{S}/run-d{n}'
if 'quick' in O and ('manual' in O or os.path.exists(R)):
    raise SystemExit('Quick matchmaking needs a fresh test run number and is not a manual challenge.')
A,B=f'd{n}-a',f'd{n}-b'; P=48400+20*n
IE2='ie2' in O; W='Duel' if IE2 else 'Joueur'; NA,NB=f'{W}{n}A',f'{W}{n}B'; GAME='ie2' if IE2 else 'ie1'
sa=O.get('sa',C+('/ie2-ch10-story3-sav117-ch9-fini-caravane.sav' if IE2 else '/ie1-ch09-ie1-pg00-ch9.sav')); sb=O.get('sb',C+('/ie2-ch09-story3-sav99-ch8-fini-parlez-lina.sav' if IE2 else '/ie1-ch10-ie1-pg05-ch10.sav'))
def seed(who,name,save,cart): 
    L={'P':'en','I':'it','S':'es'}.get(cart[3]); env=dict(os.environ,**({'FIRST':C+'/en-ch01.sav' if cart=='YEEP' else f'{S}/sav/{L}-ie{"12"[cart[0]=="B"]}-ch01.sav'} if L else {})); 
    print(subprocess.run([sys.executable,'seedhi.py',who,name,save,cart],capture_output=True,text=True,env=env).stdout.strip()[-60:])
if 'noseed' not in O: seed(A,NA,sa,O.get('ca','BEEF' if IE2 else 'YEEF')); seed(B,NB,sb,O.get('cb','BEEF' if IE2 else 'YEEF'))
def clear():  # this pair's own games, left by a run that was stopped
    for l in subprocess.run(['pgrep','-f','/ie[12](en|it|es)?( |$)'],capture_output=True,text=True).stdout.split():
        try:
            if os.readlink(f'/proc/{l}/fd/1').startswith(R+'/'): os.kill(int(l),signal.SIGKILL)
        except OSError: pass
if 'quick' in O: os.makedirs(R)  # fresh run only: never replace an earlier test folder
else: clear(); subprocess.run(['rm','-rf',R]); os.makedirs(R)
procs=[]
for w,p,nm in ((A,P,NA),(B,P+10,NB)):
    if os.path.exists(f'cut-{w}'): os.remove(f'cut-{w}')
    procs.append(subprocess.Popen([sys.executable,'side.py',w,GAME,str(p),'1',nm],env={**os.environ,'NET':O.get('net','0,0,0')},stdout=open(f'{R}/side-{w}.log','w'),stderr=subprocess.STDOUT))
time.sleep(2)
def idt(w,nm,cart): t=account(w); c=next((c for c in call('GET','/v1/online/characters'+q(GAME),token=t)[1]['characters'] if c['name']==nm),None) or character(t,nm,slot=1,game=GAME); return c['id'],ticket(t,c['id'],GAME,c['cartridge'])
ia,ta=idt(A,NA,0); ib,tb=idt(B,NB,0)
x=[]
for g,p,t in (('A',P,ta),('B',P+10,tb)):
    x+= [f'{g}:NTR_ONLINE_SERVER=ws://127.0.0.1:{p+1}/v1/online/ws',f'{g}:NTR_ONLINE_TICKET={t}',f'{g}:NTR_ONLINE_SOCIAL_URL=http://127.0.0.1:{p}/social',f'{g}:NTR_ONLINE_TICKET_URL=http://127.0.0.1:{p}/ticket']
    if 'win' in O: x+=[f'{g}:NTR_WINDOW=1',f'{g}:DISPLAY=:{95+(g=="B")}',f'{g}:SDL_VIDEODRIVER=x11',f'{g}:NTR_WINDOW_SIZE=1280x720',f'{g}:NTR_CONFIG={S}/srv/fr-{g.lower()}.ini']
if 'quick' in O: x+=['A:NTR_VERSUS=quick','B:NTR_VERSUS=quick']
else: x+=[f'A:NTR_VERSUS=challenge:{ib}' if 'manual' not in O else 'A:NTR_VERSUS=none','B:NTR_VERSUS=accept' if 'manual' not in O else 'B:NTR_VERSUS=none']
x+=[f'FREE={O.get("fps","60")}','NTR_3D_SCALE='+O.get('scale','1')]
if IE2: x.append('NTR_ONLINE_IE2=1')
if 'exb' in O: x.append('B:EXE='+O['exb'])
if 'env' in O: x+=O['env'].split(';')
exe=O.get('exe',S+('/ie2bin/ie2' if IE2 else '/ie1bin/ie1'))
pr=subprocess.Popen([sys.executable,E+'/tools/bot/pair.py','serve',exe,R,sa,sb,*x],env={**os.environ,'NTR_ONLINE_TICKET_KEY':'0123456789abcdef0123456789abcdef'},stdout=open(R+'/drv.log','w'),stderr=subprocess.STDOUT)
SH={'BEEF':0,'BEEP':0x620,'BEEI':0x3C0,'BEES':0x1E0,'BEBF':0,'BEBP':0x620,'BEBI':0x3C0,'BEBS':0x1E0,'YEEF':0,'YEEP':0x560,'YEEI':0x200,'YEES':0x120}
at={g:(0x020CA380-SH[O.get(k,'BEEF')],0x020E8CD4-SH[O.get(k,'BEEF')],0x7f,0x7d,0x88) if IE2 else (0x020CAC40-SH[O.get(k,'YEEF')],0x020E9354-SH[O.get(k,'YEEF')],0x7e,0x7d,0x86) for g,k in (('a','ca'),('b','cb'))}
def ask(c): return drive.ask(R,c)
def rd(g,a,k): return bytes.fromhex(re.search(r':\s*([0-9a-f ]+)$',ask(f'{g} r {a:x} {k}').split('\n')[0])[1].replace(' ',''))
def st(g):
    m,s,p,o,gl=at[g]; b=rd(g,m,0x90); s=rd(g,s,12); u=lambda x,i:int.from_bytes(x[i:i+4],'little'); return u(b,0),b[p],b[o],b[gl],b[gl+1],(u(s,0),u(s,4),u(s,8))
def log(g): return open(f'{R}/{g}/log','rb').read()
for _ in range(100):
    if os.path.exists(R+'/ctl'): break
    time.sleep(.1)
time.sleep(1); t0=time.time(); last=0; per=(None,0); kick=None; diff=0; dn=0; out=open(R+'/play.txt','w'); worst=0; hurried=set()
def say(l): out.write(f'{time.time()-t0:6.0f}s {l}\n'); out.flush()
if 'manual' in O: print('ready',R,flush=True); pr.wait(); sys.exit()
H=float(O['hurry'] or 20) if 'hurry' in O else None; cut=[float(v) for v in O['cut'].split(',')] if 'cut' in O else None; q=float(O['quit']) if 'quit' in O else None
gone=set(); lost=0
again=[h for h in O.get('rematch','').split(',') if h]; played=0
def key(g,*k): subprocess.run(['xdotool','key','--delay','120',*k],env={**os.environ,'DISPLAY':f':{95+(g=="b")}'})
def click(g): subprocess.run(['xdotool','mousemove','640','322','click','1'],env={**os.environ,'DISPLAY':f':{95+(g=="b")}'})  # the other player, beside
def stop(g):
    for l in subprocess.run(['pgrep','-f','/ie[12](en|it|es)?( |$)'],capture_output=True,text=True).stdout.split():
        try:
            if os.readlink(f'/proc/{l}/fd/1').startswith(f'{R}/{g}/'): os.kill(int(l),signal.SIGTERM)
        except OSError: pass
def cap(nm):
    for g in 'ab': subprocess.run(['import','-window','root',f'{R}/{nm}-{g}.png'],env={**os.environ,'DISPLAY':f':{95+(g=="b")}'})
while time.time()-t0<float(O.get('time','1200')):
    if all(log(g).count(b'back in the world')>played for g in 'ab' if g not in gone):
        say('back'); played+=1
        if played>len(again) or gone: break
        how=again[played-1]; ask('w 90'); cap(f'result{played}'); say(f'rematch: {how}')
        if how=='both': key('a','Return'); key('b','Return')          # at the same moment
        elif how=='no':                                                # B goes on, is asked, says no; then asks A in turn
            key('b','Down','Return'); ask('w 40'); key('a','Return'); ask('w 60'); cap(f'asked{played}'); key('b','f'); ask('w 40'); cap(f'card{played}')
            key('b','Down','Return'); ask('w 40'); cap(f'no{played}'); ask('w 240'); click('b'); ask('w 60'); key('b','Down','Return'); ask('w 60'); cap(f'again{played}'); key('a','f'); ask('w 40'); key('a','Return')
        elif how=='gone':                                              # A leaves, B asks
            stop('a'); ask('b w 120'); cap(f'left{played}'); key('b','Return'); ask('b w 90'); cap(f'gone{played}'); break
        else: key('a','Return'); say('A asks'); ask('w 60'); cap(f'asked{played}'); key('b','Return'); say('B says yes')
        ask('w 60'); cap(f'yes{played}'); per=(None,0); hurried=set(); last=0; continue
    try: ask('w 60' if 'idle' in O else 'bot 60')
    except Exception as e: say(f'driver {e!r}'); break
    if 'endless' in O and per[0]==12 and not gone:  # the shoot-out never ends: 3 - 3 again at the start of a round
        r=[rd(g,at[g][1],20) for g in 'ab']
        if 'lose' in O and r[0]==r[1] and not any(r[0][12:]) and r[0][8]>=2 and r[0][8]!=lost:  # B's last round was never closed
            lost=r[0][8]; ask(f'b poke {at["b"][1]+8:x} {lost-1:02x}0000000200000002000000'); say(f'B loses round {lost}')
        elif r[0]==r[1] and not any(r[0][12:]) and r[0][8]>3:  # back to 3 - 3 in the fourth round
            for g in 'ab': ask(f'{g} poke {at[g][1]:x} 030000000300000003000000')
    if gone or time.time()-last<3: continue
    last=time.time(); a,b=st('a'),st('b'); same=a[3:]==b[3:]; worst=max(worst,abs(a[0]-b[0])) if a[1]==b[1] else worst; diff=0 if same else diff+1; dn=max(dn,diff)
    say(f'a {a} b {b} {"" if same else "<>"}')
    if a[1]>=1 and kick is None and b'the pitch is there' in log('a'): kick=time.time()
    if a[1]!=per[0]: per=(a[1],time.time())
    late=a[1] in (1,4,7,10)
    if H and late and time.time()-per[1]>H*60/float(O.get('fps','60')) and a[1] not in hurried:
        hurried.add(a[1])
        if 'kicks' in O: ask(f'a poke {at["a"][0]+at["a"][4]:x} 0000; b poke {at["b"][0]+at["b"][4]:x} 0000')
        if 'goal' in O and a[1]==4: ask(' ; '.join(f'{g} poke {at[g][0]+at[g][4]:x} 0100' for g in 'ab'))
        ask(f'a poke {at["a"][0]:x} a0d20000a0d20000; b poke {at["b"][0]:x} a0d20000a0d20000'); say('hurried')
    if cut and kick and time.time()-kick>cut[0]:
        d=cut[1]; cut=None; f=f'cut-{B}'; open(f,'w').close(); threading.Timer(d,lambda: os.path.exists(f) and os.remove(f)).start(); say(f'cut {d}')
    if q and kick and time.time()-kick>q:
        q=None; gone.add('b'); say('quit b'); stop('b')
try: ask('shot end'); ask('quit')
except Exception: pass
time.sleep(1.5)
for g in 'ab': print(g,*[l.decode('utf8','replace') for l in log(g).split(b'\n') if re.match(rb'\[versus\] (over|back|shoot|kick|the film|the link|the other|the match|no match)|.*(abort|crash|assert|unsupported)',l)][-9:],sep='\n   ')
KH=[len(re.findall(rb'\[versus\] kick \d+: here',log(g))) for g in 'ab']; print('kicks logged',KH,'put right',len(re.findall(rb'count is kept',log('b'))),'refused',len(re.findall(rb'not one this',log('b'))))
print(f'pair {n} {O} {time.time()-t0:.0f}s; clocks at most {worst/30:.1f} game s apart; goals differed in {dn} samples in a row at most')
print(sql(f"select m.* from online.matches m where '{ia}' in (home_character_id::text,away_character_id::text) order by 1 desc limit 1") if 0 else sql("select row_to_json(m) from online.matches m where position('%s' in row_to_json(m)::text)>0"%ia)[-700:])
for p in procs: p.kill()
pr.kill()
clear()
