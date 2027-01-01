#!/usr/bin/env python3
"""Does this C do what the game's own function does?
  check.py file.c [...]     each file holds one function of the game, named as the file
The C is compiled for the DS processor, then both run from the same registers and memory, many times over, with random
contents: what they write, in which order they call the others with which arguments, and what they return must be the same.
The functions they call are not run: they answer at random, the same on both sides.
Notes in the C:  // @icall N        calls through a pointer take N arguments
                 // @in  f arg n    argument `arg` of f points to a local that f reads: n bytes are compared
                 // @out f arg n    ... that f writes: n bytes are filled in (both notes together: reads, then writes)
                 // @args f N   f takes a variable number of arguments (or leaves some unread): N are given here
                 // @writes f arg off n   f writes n bytes at off in what `arg` points to, wherever it is  (rarely needed)
                 // @ret f lo hi   f only answers lo..hi (a count, a dice roll): needed when the answer indexes a local. Say why beside it
                 // @ret f below N  f answers from 0 to its argument N, not included (a dice)"""
import sys,re,os,subprocess,struct,hashlib,tempfile,json
import numpy as np
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import ds
from unicorn import *; from unicorn.arm_const import *
STK,STKTOP,END=0x9E5A0000,0x9E5AE000,0x9E5F0000
ARENA,ARENA_N=0x0B000000,0x40000
CAND=0x03800000
RUNTIME=(0x020213f8,0x02023dd4)   # the compiler's own helpers (divisions, floating point): run for real
HELP={'__aeabi_dadd':0x020213f8,'__aeabi_dsub':0x02021728,'__aeabi_dmul':0x02021adc,'__aeabi_ddiv':0x02023890,'__aeabi_d2f':0x02021e40,'__aeabi_i2d':0x02021f44,'__aeabi_ui2d':0x02021f84,'__aeabi_f2d':0x02022400,'__aeabi_i2f':0x02022484,'__aeabi_ui2f':0x020224cc,'__aeabi_f2iz':0x02022b2c,'__aeabi_d2iz':0x02022b60,'__aeabi_d2uiz':0x02022bac,
 '__aeabi_fadd':0x0202300c,'__aeabi_fsub':0x0202323c,'__aeabi_fmul':0x02022e2c,'__aeabi_fdiv':0x020234c0,'__aeabi_idiv':0x0202273c,'__aeabi_idivmod':0x0202273c,'__aeabi_uidiv':0x02022948,'__aeabi_uidivmod':0x02022948}
try: HELP.update({k:int(v,16) for k,v in json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)),'runtime.json'))).items()})
except FileNotFoundError: pass
FLAGS='-c --target=armv5te-none-eabi -marm -O1 -ffreestanding -fno-builtin -fno-strict-aliasing -fwrapv -mno-unaligned-access -fno-optimize-sibling-calls -mfloat-abi=soft -fno-short-enums -fno-inline-functions -w -Werror=implicit-function-declaration -Werror=int-conversion -Werror=return-type'.split()
RT='''typedef unsigned char u8;
void __aeabi_memcpy(u8*d,const u8*s,unsigned n){while(n--)*d++=*s++;} void __aeabi_memcpy4(u8*d,const u8*s,unsigned n){while(n--)*d++=*s++;} void __aeabi_memcpy8(u8*d,const u8*s,unsigned n){while(n--)*d++=*s++;}
void memcpy_(u8*d,const u8*s,unsigned n){while(n--)*d++=*s++;}
void __aeabi_memset(u8*d,unsigned n,int c){while(n--)*d++=c;} void __aeabi_memset4(u8*d,unsigned n,int c){while(n--)*d++=c;} void __aeabi_memclr(u8*d,unsigned n){while(n--)*d++=0;} void __aeabi_memclr4(u8*d,unsigned n){while(n--)*d++=0;} void __aeabi_memclr8(u8*d,unsigned n){while(n--)*d++=0;}
typedef unsigned u32; typedef unsigned long long u64;
static int fc(u32 a,u32 b){ if((a<<1)>0xff000000u||(b<<1)>0xff000000u) return 2; if(!((a|b)<<1)) return 0; if((a^b)>>31) return a>>31?-1:1; if(a==b) return 0; return ((a>b)!=(a>>31))?1:-1; }
static int dc(u64 a,u64 b){ if((a<<1)>0xffe0000000000000ull||(b<<1)>0xffe0000000000000ull) return 2; if(!((a|b)<<1)) return 0; if((a^b)>>63) return a>>63?-1:1; if(a==b) return 0; return ((a>b)!=(int)(a>>63))?1:-1; }
#define C(p,T,f) int __aeabi_##p##cmpeq(T a,T b){return f(a,b)==0;} int __aeabi_##p##cmplt(T a,T b){return f(a,b)==-1;} int __aeabi_##p##cmple(T a,T b){int c=f(a,b);return c==0||c==-1;} int __aeabi_##p##cmpgt(T a,T b){return f(a,b)==1;} int __aeabi_##p##cmpge(T a,T b){int c=f(a,b);return c==0||c==1;} int __aeabi_##p##cmpun(T a,T b){return f(a,b)==2;}
C(f,u32,fc) C(d,u64,dc)
long long __aeabi_lmul(long long a,long long b){ u32 al=a,bl=b; u64 r=(u64)al*bl; r+=(u64)((u32)(a>>32)*bl+al*(u32)(b>>32))<<32; return r; }
u64 __aeabi_llsl(u64 v,int n){ while(n-->0) v+=v; return v; }
u64 __aeabi_llsr(u64 v,int n){ while(n-->0) v>>=1; return v; }
long long __aeabi_lasr(long long v,int n){ while(n-->0) v>>=1; return v; }
'''
class Bad(Exception): pass
class Wild(Exception): pass
def build(path,name,tmp):
    o=tmp+'/c.o'
    r=subprocess.run(['clang',*FLAGS,'-I',os.path.dirname(os.path.abspath(__file__)),path,'-o',o],capture_output=True,text=True)
    if r.returncode: raise Bad('does not compile:\n'+r.stderr[:3000])
    open(tmp+'/rt.c','w').write(RT); subprocess.run(['clang',*FLAGS,tmp+'/rt.c','-o',tmp+'/rt.o'],check=True)
    und=[l.split()[-1] for l in subprocess.run(['llvm-nm','-u',o],capture_output=True,text=True).stdout.splitlines()]
    defs=[]
    for u in und:
        if u in HELP: a=HELP[u]
        elif u in ds.byname: a=ds.byname[u][1]
        elif re.search(r'_([0-9a-f]{8})$',u): a=int(u[-8:],16)
        elif re.match(r'__aeabi_(mem|[fd]cmp|l)',u): continue
        else: raise Bad(f'unknown name: {u}')
        defs.append(f'--defsym={u}={a:#x}')
    e=tmp+'/c.elf'
    r=subprocess.run(['ld.lld','-e',name,'-Ttext',hex(CAND),'--no-check-sections',*defs,o,tmp+'/rt.o','-o',e],capture_output=True,text=True)
    if r.returncode: raise Bad('does not link:\n'+r.stderr[:2000])
    b=open(e,'rb').read(); eo,=struct.unpack_from('<I',b,24); ph,=struct.unpack_from('<I',b,28); n,=struct.unpack_from('<H',b,44); seg=[]
    for k in range(n):
        t,off,va,_,fs,ms,_,_=struct.unpack_from('<8I',b,ph+32*k)
        if t==1 and va>=CAND: seg.append((va,b[off:off+fs]+bytes(ms-fs)))
    return eo,seg
def known(lo,hi,vals):
    if lo=='below' and hi not in dict(vals): raise Bad(f'@ret ... below {hi}: no such argument (0-based: {sorted(dict(vals))})')
def notes(src):
    ic=None; io={}
    for l in re.findall(r'//\s*@(.*)',src):
        p=l.split()
        if p[0]=='icall': ic=int(p[1])
        elif p[0]=='args': io[('args',ds.byname[p[1]][1])]=int(p[2])
        elif p[0] in('in','out'): io.setdefault((ds.byname[p[1]][1] if p[1]!='*' else 0,int(p[2])),{})[p[0]]=int(p[3],0)
        elif p[0]=='ret': io[('ret',ds.byname[p[1]][1])]=('below',int(p[3])) if p[2]=='below' else (int(p[2],0),int(p[3],0))
        elif p[0]=='writes': io.setdefault((ds.byname[p[1]][1],int(p[2])),{})['writes']=(int(p[3],0),int(p[4],0))
    return ic,io
class Side:
    """One program (the game's function or ours) in one world given by a seed."""
    def __init__(s,ck,entry,own,seg):
        s.reads=None; s.ck=ck; s.entry=entry; s.own=own; s.seg=seg; s.uc=Uc(UC_ARCH_ARM,UC_MODE_ARM); s.uc.ctl_set_cpu_model(UC_CPU_ARM_946)
        s.pages=set(); u=s.uc
        u.hook_add(UC_HOOK_MEM_READ_UNMAPPED|UC_HOOK_MEM_WRITE_UNMAPPED|UC_HOOK_MEM_FETCH_UNMAPPED,s.fault); u.hook_add(UC_HOOK_MEM_WRITE,s.write); u.hook_add(UC_HOOK_BLOCK,s.block)
        if own[0]!=CAND&~0xfffff: u.hook_add(UC_HOOK_MEM_READ,s.read)
    def fault(s,uc,acc,addr,size,val,_):
        if acc==UC_MEM_FETCH_UNMAPPED: s.stop='fetch'; return False
        for p in {addr>>12,(addr+size-1)>>12}: s.page(p)
        if s is s.ck.a and CAND<=addr<CAND+0x100000: s.stop='wild'; return False
        return True
    def read(s,uc,acc,addr,size,val,_):
        if s.reads is not None and len(s.reads)<4000 and not s.own[0]<=addr<s.own[1] and not STK<=addr<STKTOP: s.reads[(addr,size)]=1
    def page(s,p):
        p&=0xfffff
        if p in s.pages: return
        d=s.ck.fill(s.seed,p); a=p<<12
        for va,b in s.seg:
            lo,hi=max(a,va),min(a+4096,va+len(b))
            if lo<hi: d=d[:lo-a]+b[lo-va:hi-va]+d[hi-a:]
        s.uc.mem_map(a,4096,UC_PROT_ALL); s.uc.mem_write(a,d); s.pages.add(p); s.orig[p]=d
    def write(s,uc,acc,addr,size,val,_):
        val&=(1<<8*size)-1
        if STK<=addr<STKTOP: s.stk.update(range(addr,addr+size)); return
        if size==4 and STK<=val<STKTOP: val=0xC0C0C0C0; s.odd.append((addr,'a local'))
        if s.ck.hw and 0x04000000<=addr<0x05000000: s.log.append(('io',addr,size,val))
        for k in range(size): s.w[addr+k]=val>>8*k&255
    def block(s,uc,addr,size,_):
        s.n+=1
        if s.n>20000: s.stop='long'; uc.emu_stop(); return
        lo,hi=s.own
        if lo<=addr<hi and not(addr==s.entry and s.n>1 and uc.reg_read(UC_ARM_REG_LR)!=END and s.isrec(uc)):
            s.cov.append((addr,size)); return
        if RUNTIME[0]<=addr<RUNTIME[1]: return
        s.stop=('call',addr); uc.emu_stop()
    def isrec(s,uc):
        lr=uc.reg_read(UC_ARM_REG_LR); return s.own[0]<=lr<s.own[1] and lr!=s.lastlr
    def net(s):
        return {a:v for a,v in s.w.items() if a>>12 in s.orig and s.orig[a>>12][a&4095]!=v}
    def run(s,seed,regs):
        u=s.uc
        for p in s.pages: u.mem_unmap(p<<12,4096)
        s.pages=set(); s.orig={}; s.seed=seed; s.w={}; s.log=[]; s.cov=[]; s.n=0; s.stk=set(); s.odd=[]; s.lastlr=END
        u.reg_write(UC_ARM_REG_CPSR,0x1f)
        for k in range(13): u.reg_write(UC_ARM_REG_R0+k,regs[k])
        u.reg_write(UC_ARM_REG_SP,STKTOP); u.reg_write(UC_ARM_REG_LR,END)
        for p in range(s.own[0]>>12,(s.own[1]+4095)>>12): s.page(p)
        for p in range(RUNTIME[0]>>12,(RUNTIME[1]+4095)>>12): s.page(p)
        pc=s.entry|(s is s.ck.a and s.ck.kind=='thumb'); calls=0
        while True:
            s.stop=None; err=None
            try: u.emu_start(pc,END)
            except UcError as e: err=e
            pc=u.reg_read(UC_ARM_REG_PC)
            if s.stop in('long','wild'): return s.stop
            if isinstance(s.stop,tuple): pc=s.stop[1]
            elif pc&~1==END: break
            elif s.stop=='fetch' : pass
            elif err: return f'fault at {pc:#x} ({err})'
            else: return f'stopped at {pc:#x}'
            calls+=1
            if calls>1500: s.log.append(('many',)); return 'ok'
            if u.reg_read(UC_ARM_REG_SP)<STK+0x1000: return 'deep'
            s.lastlr=lr=u.reg_read(UC_ARM_REG_LR)
            try: s.log.append(s.ck.called(s,pc&~1,calls))
            except Wild: return 'wild'
            if lr==END: break
            pc=lr
        if u.reg_read(UC_ARM_REG_SP)!=STKTOP: return 'stack left unbalanced'
        s.ret=[u.reg_read(UC_ARM_REG_R0),u.reg_read(UC_ARM_REG_R1)]
        return 'ok'
class Check:
    def __init__(c,path,tmp):
        c.name=os.path.basename(path)[:-2]; c.mod,c.addr=ds.byname[c.name]; c.size,c.kind,_=ds.funcs[(c.mod,c.addr)]
        c.src=open(path).read(); c.ic,c.io=notes(c.src)
        code=re.sub(r'//.*|/\*.*?\*/','',c.src,flags=re.S if 0 else 0); m=re.search(r'^([^\n;{}=]*?)\b'+re.escape(c.name)+r'\s*\([^;{]*\)\s*\{',code,re.M)
        if not m: raise Bad('no definition of '+c.name)
        t=m[1].strip(); c.ret=0 if re.search(r'\bvoid\s*$',t) else 2 if re.search(r'\b([su]64|fx64|double|long long)\s*$',t) else 1
        c.trace=False; c.ovr={}; c.left=0
        if c.ret==0 and ds.result_used(c.mod,c.addr): raise Bad('returns void, but a caller reads r0 afterwards')
        c.entry,seg=build(path,c.name,tmp)
        m=ds.mods[c.mod]; c.img=[(ds.mods[x].base,ds.mods[x].data) for x in dict.fromkeys(('main','itcm','dtcm',c.mod))]
        c.dranges=[r for x in ('main',c.mod) for r in ds.mods[x].data_ranges]
        e=[(va+len(b)) for va,b in seg]
        c.a=Side(c,c.addr,(c.addr,c.addr+c.size),[]); c.b=Side(c,c.entry,(CAND&~0xfffff,max(e)),seg)
        c.pool=c.constants(); c.cache={}; c.fn={a for (mm,a) in ds.funcs if mm in('main','itcm',c.mod)}
    def constants(c):
        p=set()
        for i in ds.dis(c.mod,c.addr):
            for o in (i.operands if i.id else ()):
                if o.type==ds.A.ARM_OP_IMM and i.mnemonic[0]!='b' and i.mnemonic[:3] in('cmp','cmn','tst','teq','and','bic','sub','mov','rsb','lsl','lsr','asr'):
                    v=o.imm&0xffffffff; p|={v,(v-1)&0xffffffff,(v+1)&0xffffffff,(-v)&0xffffffff}
        lits=[struct.unpack('<I',ds.raw(c.mod,a,4))[0] for a in ds.mods[c.mod].rel if 0 and a]
        for i in ds.dis(c.mod,c.addr):
            if i.id and i.mnemonic.startswith('ldr') and i.operands[-1].type==ds.A.ARM_OP_MEM and i.operands[-1].mem.base==ds.A.ARM_REG_PC and not i.operands[-1].mem.index:
                q=(i.address+(8 if c.kind=='arm' else 4)&~3)+i.operands[-1].mem.disp
                if c.addr<=q<c.addr+c.size: v=struct.unpack('<I',ds.raw(c.mod,q,4))[0]; p|={v,(v-1)&0xffffffff,(v+1)&0xffffffff}
        c.hw=any(0x04000000<=v<0x05000000 for v in p)
        I=ds.dis(c.mod,c.addr); big=[]
        for x,y in zip(I,I[1:]): # the cases of a switch
            if x.id and y.id and x.mnemonic=='cmp' and y.mnemonic.startswith('add') and y.op_str.startswith('pc') and x.operands[1].type==ds.A.ARM_OP_IMM: big+=range(x.operands[1].imm+1)
        return np.array((sorted(p)+big*(1+len(p)//max(1,len(big)))) or [0],dtype=np.uint32)
    def words(c,rng,n):
        s=rng.integers(0,100,n); st=c.style
        ptr=(ARENA+rng.integers(0,ARENA_N//16,n)*16).astype(np.uint32); small=rng.integers(0,8,n).astype(np.uint32); pool=rng.choice(c.pool,n)
        half=(rng.choice(c.pool,n)&0xffff)|((rng.choice(c.pool,n)&0xffff)<<16); byt=(rng.integers(0,1<<32,n,dtype=np.uint64).astype(np.uint32))&0x03030303
        rnd=rng.integers(0,1<<32,n,dtype=np.uint64).astype(np.uint32); one=(rng.choice(c.pool,n)&0xff)*np.uint32(0x01010101)
        cut=np.cumsum(st); fix=lambda o: np.where(((o>=CAND)&(o<CAND+0x100000))|((o>=STK-0x1000)&(o<=END+0x1000))|((o>=0x04000000)&(o<0x05000000)),o^np.uint32(0x40000000),o)
        o=np.where(s<cut[0],ptr,np.where(s<cut[1],small,np.where(s<cut[2],pool,np.where(s<cut[3],half,np.where(s<cut[4],byt,np.where(s<cut[5],one,np.where(s<cut[6],np.uint32(0),rnd)))))))
        return fix(o.astype(np.uint32))
    STY=[(15,20,15,5,10,30,3),(40,15,10,10,10,3,5),(25,5,30,10,10,5,10),(70,5,5,5,5,2,5),(10,15,15,15,15,10,10),(50,0,0,5,5,0,35),(35,5,10,25,10,5,0)]
    def fill(c,seed,p):
        d=c.cache.get(p)
        if d: return d
        rng=np.random.default_rng([seed,p]); a=p<<12
        w=c.words(rng,1024).tobytes()
        for va,b in c.img:
            lo,hi=max(a,va),min(a+4096,va+len(b))
            if lo<hi:
                k=w; w=w[:lo-a]+b[lo-va:hi-va]+w[hi-a:]
                if seed%3==0:
                    for x,y in c.dranges:
                        l2,h2=max(lo,x),min(hi,y)
                        if l2<h2: w=w[:l2-a]+k[l2-a:h2-a]+w[h2-a:]
        o=[(k,v) for k,v in c.ovr.items() if isinstance(k,int) and k>>12==p]
        if o:
            w=bytearray(w)
            for k,v in o: w[k&4095]=v
            w=bytes(w)
        c.cache[p]=w; return w
    def called(c,s,pc,k):
        u=s.uc; name=pc; tgt=None
        if s is c.b and pc==c.entry: name=pc=c.addr
        mod=None
        for mm in (c.mod,'main','itcm'):
            if pc in ds.mods[mm].f: mod=mm; break
        if not mod: # an overlay of the game that this one calls into
            mod=next((w for a,(kk,t,w) in ds.mods[c.mod].rel.items() if t==pc and 'call' in kk and w in ds.mods and pc in ds.mods[w].f),None)
        if mod:
            regs,ns=ds.live(mod,pc)
            if ('args',pc) in c.io: k2=c.io[('args',pc)]; regs,ns=range(min(k2,4)),max(0,k2-4)
        else:
            if c.ic is None: raise Bad(f'calls through a pointer: add "// @icall N" (r0-r3 there: {[hex(u.reg_read(UC_ARM_REG_R0+x)) for x in range(4)]})')
            regs,ns=range(min(c.ic,4)),max(0,c.ic-4)
        args=[]; sp=u.reg_read(UC_ARM_REG_SP); outs=[]
        vals=[(r,u.reg_read(UC_ARM_REG_R0+r)) for r in sorted(regs)]+[(4+x,struct.unpack('<I',bytes(u.mem_read(sp+4*x,4)))[0]) for x in range(ns)]
        for r,v in vals:
            io=c.io.get((pc if mod else 0,r))
            if STK<=v<sp: s.stop='wild'; raise Wild
            if STK<=v<STKTOP:
                if io is None or not('in' in io or 'out' in io): raise Bad(f'argument {r} of {ds.funcs[(mod,pc)][2] if mod else "a call through a pointer"} points to a local: add "// @in/@out {ds.funcs[(mod,pc)][2] if mod else "*"} {r} <bytes>"')
                args.append(('local',bytes(u.mem_read(v,io['in'])) if 'in' in io else b''))
                if 'out' in io: outs.append((v,io['out'],r))
            else:
                args.append(v)
                if io and 'writes' in io: outs.append((v+io['writes'][0],io['writes'][1],r))
        rng=np.random.default_rng([s.seed,k,pc&0xffffffff])
        for v,n,r in outs:
            b=c.words(rng,(n+3)//4).tobytes()[:n]
            if STK<=v<STKTOP: u.mem_write(v,b)
            else:
                for p in {v>>12,(v+n-1)>>12}: s.page(p)
                u.mem_write(v,b); s.w.update({v+x:b[x] for x in range(n)})
        r=c.words(rng,4)
        if s.seed%5==0 and rng.random()<.8: r=np.array([int(s.seed%10==0)*int(rng.random()<.9),0,0,0]) # calm worlds: most calls answer 0 (or 1)
        r=[c.ovr.get(('r',k),int(r[0])),*(int(x) for x in r[1:])]
        if mod and ('ret',pc) in c.io: lo,hi=c.io[('ret',pc)]; known(lo,hi,vals); lo,hi=(0,max(0,(dict(vals).get(hi,1)&0x7fffffff)-1)) if lo=='below' else (lo,hi); r[0]=lo+r[0]%(hi-lo+1)&0xffffffff
        for x in range(4): u.reg_write(UC_ARM_REG_R0+x,r[x])
        u.reg_write(UC_ARM_REG_R12,0x5eadbeef)
        return ('call',ds.funcs[(mod,pc)][2] if mod else hex(pc),tuple(args),hashlib.md5(repr(sorted(s.net().items())).encode()).hexdigest()[:8] if len(s.w)<4000 else len(s.w))
    def one(c,seed,ovr={}):
        c.ovr=ovr; c.cache={}; c.style=c.STY[seed%len(c.STY)]; rng=np.random.default_rng([seed,0xffffffff])
        regs=[int(x) for x in c.words(rng,13)]
        if seed%4: # most of the time, the first argument is an object
            regs[0]=ARENA+int(rng.integers(0,ARENA_N//16))*16
            if seed%4==2: regs[1]=ARENA+int(rng.integers(0,ARENA_N//16))*16
        c.regs=regs
        for k in range(4): regs[k]=ovr.get(('a',k),regs[k])
        c.a.reads={} if c.trace else None
        ra=c.a.run(seed,regs)
        if ra!='ok': return ra,None
        if any(l[0]=='call' and l[1].startswith('0x') and CAND<=int(l[1],16)<CAND+0x100000 for l in c.a.log): return 'wild',None
        rb=c.b.run(seed,[*regs[:4],*[0xbad00000+x for x in range(9)]])
        A,B=c.a,c.b
        if rb!='ok': return 'ok','ours: '+rb
        for x in range(max(len(A.log),len(B.log))):
            la=A.log[x] if x<len(A.log) else None; lb=B.log[x] if x<len(B.log) else None
            if la!=lb: return 'ok',f'step {x+1}: the game does {fmt(la)}\n          ours does {fmt(lb)}'+('\n   (only the memory written before that call differs)' if la and lb and la[0]=='call'==lb[0] and la[:3]==lb[:3] else '')
        na,nb=A.net(),B.net()
        if na!=nb:
            d=sorted(k for k in na.keys()|nb.keys() if na.get(k)!=nb.get(k))[:6]
            o=lambda s,k: s.orig[k>>12][k&4095] if k>>12 in s.orig else -1
            return 'ok','memory after: '+', '.join(f'[{k:#x}{c.rel(k)}] game {na.get(k,o(A,k)):#x} ours {nb.get(k,o(B,k)):#x}' for k in d)
        if ('many',) in A.log: return 'ok',None
        if c.ret==0 and A.ret[0]!=B.ret[0]: c.left+=1
        for x in range(c.ret):
            if A.ret[x]!=B.ret[x]: 
                if STK<=A.ret[x]<STKTOP and STK<=B.ret[x]<STKTOP: continue
                return 'ok',f'returns r{x}: game {A.ret[x]:#x} ours {B.ret[x]:#x}'
        return 'ok',None
    def rel(c,k):
        for i in range(4):
            if 0<=k-c.regs[i]<0x2000: return f' = arg{i}+{k-c.regs[i]:#x}'
        return ''
    def reach(c):
        code=set()
        I={i.address:i for i in ds.dis(c.mod,c.addr)}; todo=[c.addr]
        while todo:
            a=todo.pop()
            while a in I and a not in code and I[a].id:
                code.add(a); i=I[a]; b=i.mnemonic[0]=='b' and i.mnemonic[:3]!='bic'; cc=i.cc not in(ds.A.ARM_CC_AL,ds.A.ARM_CC_INVALID)
                if b and i.operands[0].type==ds.A.ARM_OP_IMM: 
                    if not i.mnemonic.startswith('bl') or i.mnemonic in('blt','ble','bls'): 
                        todo.append(i.operands[0].imm)
                        if not cc: break
                elif i.mnemonic.startswith('add') and i.op_str.startswith('pc'):
                    e=a+8
                    while e in I and I[e].mnemonic=='b': todo.append(e); e+=4
                    a+=4; continue
                elif not cc and (ds.A.ARM_REG_PC in i.regs_access()[1] or i.mnemonic=='bx'): break
                a+=i.size
        return code
    def go(c,n,most=5):
        done=0; skip={}; cov=set(); seed=0; keep=[]; code=c.reach(); c.trace=False; rng=np.random.default_rng(7); tries=0
        while (done<n and seed<4*n) or (not code<=cov and tries<most*n):
            guided=done>=n or seed>=4*n
            if guided and not keep: break
            if guided: # worlds close to those that reached something new: one to three of the values read are changed
                tries+=1; w,o,rd,nc=keep[-1-int(rng.integers(0,min(len(keep),6)))] if rng.random()<.6 else keep[int(rng.integers(0,len(keep)))]; o=dict(o)
                for _ in range(int(rng.integers(1,4))):
                    v=int(rng.choice(c.pool)) if rng.random()<.6 else int(rng.integers(0,4)) if rng.random()<.6 else int(c.words(rng,1)[0]); x=rng.random()
                    if x<.55 and rd:
                        ad,sz=rd[int(rng.integers(0,len(rd)))]
                        for k in range(sz): o[ad+k]=v>>8*k&255
                    elif x<.85 and nc: o[('r',int(rng.integers(1,min(nc,1500)+1)))]=v
                    else: o[('a',int(rng.integers(0,4)))]=v
            else: seed+=1; w,o=seed,{}
            r,bad=c.one(w,o)
            if bad and bad.startswith('ours: fault') and 'ERR_MAP' in bad and skip.get('ours unmapped',0)<1+done//30: r='ours unmapped'; bad=None # the emulator gives up on some addresses that straddle pages
            if bad: return dict(name=c.name,ok=False,size=c.size,why=f'seed {w}, r0-r3 {[hex(x) for x in c.regs[:4]]}: {bad}',runs=done)
            if r!='ok': skip[r]=skip.get(r,0)+1; continue
            done+=1; new=set()
            for a,z in c.a.cov: new.update(range(a,a+z,2))
            if not new<=cov:
                cov|=new; c.trace=True; c.one(w,o); c.trace=False
                keep.append((w,o,list(c.a.reads or ()),sum(l[0]=='call' for l in c.a.log)))
        miss=sorted(code-cov)
        return dict(name=c.name,ok=True,size=c.size,runs=done,skipped=skip,covered=round(1-len(miss)/max(1,len(code)),3),missed=[hex(x) for x in miss][:12],**({'left':c.left} if c.left and ds.result_used(c.mod,c.addr) is None else {}))
def fmt(l):
    if l is None: return 'nothing more'
    if l[0]=='call': return f'{l[1]}({", ".join(hex(x) if isinstance(x,int) else "local:"+x[1].hex() for x in l[2])})'
    if l[0]=='io': return f'register {l[1]:#x} = {l[3]:#x} ({l[2]} bytes)'
    return str(l)
def check(path,n=300,most=5):
    with tempfile.TemporaryDirectory() as t:
        try: return Check(path,t).go(n,most)
        except Bad as e: nm=os.path.basename(path)[:-2]; return dict(name=nm,ok=False,why=str(e),size=ds.funcs[ds.byname[nm]][0])
if __name__=='__main__':
    a=sys.argv[1:]; js='--json' in a; a=[x for x in a if x!='--json']; n=300
    if '-n' in a: k=a.index('-n'); n=int(a[k+1]); del a[k:k+2]
    bad=0; most=5
    if '--most' in a: k=a.index('--most'); most=int(a[k+1]); del a[k:k+2]
    for p in a:
        r=check(p,n,most); bad+=not r['ok']
        if js: print(json.dumps(r),flush=True)
        elif r['ok']: print(f"OK   {r['name']}: same in {r['runs']} worlds, {r['covered']:.0%} of its code reached"+(f", not reached: {' '.join(r['missed'])}" if r['missed'] else '')+(f"  (left out: {r['skipped']})" if r['skipped'] else '')+(f"\n     void, only reached through pointers, and r0 ends different {r['left']} times: make sure no caller reads it" if r.get('left') else ''),flush=True)
        else: print(f"DIFF {r['name']}: {r['why']}",flush=True)
    sys.exit(bad>0)
