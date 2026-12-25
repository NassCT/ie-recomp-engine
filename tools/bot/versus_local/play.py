"""play.py RUN SECONDS [hurry] : both games played by the bot; a line of both sides' counts every 5 s; stops once both are back.
hurry: the clock is written near the end of each period once 40 s of it are played (normal time stays as it is without it)."""
import sys,time,os,re
sys.path.insert(0,'/home/user/ie-recomp-engine-private/tools/bot'); import drive
R='/home/user/tools/versus/run-'+sys.argv[1]; T=float(sys.argv[2]); H='hurry' in sys.argv
def c(x):
    return drive.ask(R,x) if hasattr(drive,'ask') else drive.client(R,x)
def w(g,a,n):
    m=re.search(r':\s*([0-9a-f ]+)$',c(f'{g} r {a:x} {n}').split('\n')[0]); return bytes.fromhex(m[1].replace(' ',''))
def st(g):
    b=w(g,0x020CAC40,0x90); s=w(g,0x020E9354,12); u=lambda x,i:int.from_bytes(x[i:i+4],'little')
    return u(b,0),b[0x7e],b[0x7d],b[0x86],b[0x87],(u(s,0),u(s,4),u(s,8))
def log(g): return open(f'{R}/{g}/log','rb').read()
t0=time.time(); last=0; per=(None,0); out=open(R+'/play.txt','a')
while time.time()-t0<T:
    if all(b'back in the world' in log(g) for g in 'ab'): print('both back'); break
    c('bot 60')
    if time.time()-last>5:
        last=time.time()
        a,b=st('a'),st('b'); l=f'{time.time()-t0:6.0f}s  a {a}   b {b} {"" if a[3:]==b[3:] else "<> goals"}'; print(l,flush=True); out.write(l+'\n'); out.flush()
        if a[1]!=per[0]: per=(a[1],time.time())
        if H and a[1] in(1,4,7,10) and time.time()-per[1]>float(os.environ.get('AFTER','40')) and a[0]<0xD000:
            c('ab poke 20cac40 a0d20000a0d20000'); print('hurried',flush=True)
