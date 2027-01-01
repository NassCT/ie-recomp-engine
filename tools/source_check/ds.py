# The game as extracted here (nothing of it is copied): modules, functions, names, calls.
import re,glob,os,struct,functools
import capstone, capstone.arm as A
R=os.environ.get('IE_ENGINE','/home/user/ie-recomp-engine-private'); G=os.environ.get('IE_GAME','ie1')
class Mod: pass
mods={}; funcs={}; byname={}
def _load():
    cur=None
    for l in open(f'{R}/build/recomp-{G}/manifest.tsv'):
        p=l.rstrip('\n').split('\t')
        if p[0]=='module':
            cur=Mod(); cur.name=p[1]; cur.base=int(p[2],16); cur.data=open(p[3],'rb').read(); cur.f={}; cur.data_ranges=[]; mods[p[1]]=cur
        elif p[0]=='func': cur.f[int(p[1],16)]=[int(p[2],16),p[3],p[4]]
    for m in mods.values():
        d=f'{R}/config/{G}/dsd/arm9'+('' if m.name=='main' else '/'+m.name if m.name in('itcm','dtcm') else '/overlays/'+m.name)
        m.rel={}; m.sym={}
        for l in open(d+'/relocs.txt') if os.path.exists(d+'/relocs.txt') else ():
            q=re.match(r'from:(\S+) kind:(\S+) to:(\S+) module:(.*)',l)
            if q:
                w=q[4]; o=re.search(r'\d+',w); w='ov%03d'%int(o[0]) if o else w.strip()
                m.rel[int(q[1],16)]=(q[2],int(q[3],16),w)
        for l in open(d+'/delinks.txt') if os.path.exists(d+'/delinks.txt') else ():
            q=re.match(r'\s+\.(\w+)\s+start:(\S+) end:(\S+) kind:(\w+)',l)
            if q and q[4]=='data': m.data_ranges.append((int(q[2],16),int(q[3],16)))
        for a,(s,k,n) in m.f.items(): funcs[(m.name,a)]=(s,k,n); byname[n]=(m.name,a)
_load()
_md={'arm':capstone.Cs(capstone.CS_ARCH_ARM,capstone.CS_MODE_ARM),'thumb':capstone.Cs(capstone.CS_ARCH_ARM,capstone.CS_MODE_THUMB)}
for x in _md.values(): x.detail=True; x.skipdata=True
def raw(mod,a,n):
    m=mods[mod]; return m.data[a-m.base:a-m.base+n]
@functools.lru_cache(20000)
def dis(mod,a):
    s,k,_=funcs[(mod,a)]
    return list(_md[k].disasm(raw(mod,a,s),a))
def where(a,frm='main'):
    "the function that holds address a, seen from module frm"
    for mn in (frm,'main','itcm'):
        m=mods[mn]
        if a in m.f: return mn,a
        if m.base<=a<m.base+len(m.data): 
            for b,(s,k,n) in m.f.items():
                if b<=a<b+s: return mn,b
def target(mod,i):
    r=mods[mod].rel.get(i.address)
    if r and 'call' in r[0] or r and 'branch' in r[0]:
        if r[2] in mods and r[1] in mods[r[2]].f: return r[2],r[1]
    op=i.operands[0].imm if i.operands and i.operands[0].type==A.ARM_OP_IMM else None
    if op is not None: return where(op,mod) if where(op,mod) and where(op,mod)[1]==op else None
ARGS={A.ARM_REG_R0:0,A.ARM_REG_R1:1,A.ARM_REG_R2:2,A.ARM_REG_R3:3}
_live={}
def live(mod,a,depth=6):
    "(argument registers read before being written, words of stack arguments)"
    k=(mod,a,depth)
    if k in _live: return _live[k]
    if depth==0: return (frozenset(),0)
    ptr={}
    ins={i.address:i for i in dis(mod,a)}; out=set(); nst=0; seen={}; todo=[(a,frozenset(),0)]
    while todo:
        pc,w,sp=todo.pop(); cw={}
        while pc in ins:
            if pc in seen and seen[pc]<=w: break
            seen[pc]=w if pc not in seen else seen[pc]&w
            i=ins[pc]; nx=pc+i.size; mn=i.mnemonic
            if i.id==0: break
            cc=i.cc not in(A.ARM_CC_AL,A.ARM_CC_INVALID)
            rd,wr=i.regs_access(); rd={ARGS[x] for x in rd if x in ARGS}; wr={ARGS[x] for x in wr if x in ARGS}
            if mn.startswith('push') or mn.startswith('stmdb') and 'sp!' in i.op_str:
                if rd=={3} : rd=set()
                sp+=4*len([o for o in i.operands if not(mn.startswith('stm') and o is i.operands[0])])
            elif mn.startswith('sub') and i.op_str.startswith('sp,') and i.operands[-1].type==A.ARM_OP_IMM: sp+=i.operands[-1].imm if len(i.operands)==3 else i.operands[-1].imm
            elif mn.startswith('ldr') and i.operands[-1].type==A.ARM_OP_MEM and i.operands[-1].mem.base==A.ARM_REG_SP and not i.operands[-1].mem.index:
                o=i.operands[-1].mem.disp
                if sp and o>=sp and '!' not in i.op_str: nst=max(nst,(o-sp)//4+1)
                elif not sp and o>=0: nst=max(nst,o//4+1)
            if mn=='ldr' and i.operands[1].type==A.ARM_OP_MEM and i.operands[1].mem.base==A.ARM_REG_PC and not i.operands[1].mem.index:
                q=mods[mod].rel.get((i.address+(8 if funcs[(mod,a)][1]=='arm' else 4)&~3)+i.operands[1].mem.disp); ptr[i.operands[0].reg]=(q[2],q[1]) if q and (q[2],q[1]) in funcs else None
            if mn=='bx' and ptr.get(i.operands[0].reg):
                l,s2=live(*ptr[i.operands[0].reg],depth-1); out|=l-w; nst=max(nst,s2 if sp==0 else 0)
            isbl=mn.startswith('bl') and mn[:3] not in('blt','ble','bls') or mn.startswith('blls') or mn.startswith('bllt') or mn.startswith('blle')
            isb=not isbl and i.operands and i.operands[0].type==A.ARM_OP_IMM and mn[0]=='b' and mn[:3] not in('bic','bkp')
            if isbl or (isb and i.operands[0].imm not in ins):
                t=target(mod,i)
                if t and t in funcs:
                    l,s2=live(t[0],t[1],depth-1); out|=l-w
                    if not isbl: nst=max(nst,s2 if sp==0 else 0)
                if not isbl and not cc: break
                if isbl and not cc: w=w|{0,1,2,3}
                pc=nx; continue
            if i.update_flags or mn[:3] in('cmp','cmn','tst','teq'): cw={}
            out|=rd-w-(cw.get(i.cc,set()) if cc else set())
            if cc: cw[i.cc]=cw.get(i.cc,set())|wr
            if isb:
                todo.append((i.operands[0].imm,w,sp))
                if not cc: break
                pc=nx; continue
            if not cc: w=w|wr
            if A.ARM_REG_PC in i.regs_access()[1]:
                if mn.startswith('add') and cc: # switch through a table of branches
                    e=nx+4
                    while e in ins and ins[e].mnemonic=='b': todo.append((ins[e].operands[0].imm,w,sp)); e+=4
                elif mn.startswith('add'):
                    e=nx+4
                    while e in ins and ins[e].mnemonic=='b': todo.append((ins[e].operands[0].imm,w,sp)); e+=4
                    break
                if not cc: break
            pc=nx
    _live[k]=(frozenset(out),nst); return _live[k]
_callers=None
def callers():
    global _callers
    if _callers is None:
        _callers={}
        for m in mods.values():
            for a,(k,t,w) in m.rel.items():
                if 'call' in k: _callers.setdefault((w,t),[]).append((m.name,a,k))
    return _callers
def result_used(mod,a):
    "does a caller read r0 after the call? True/False, None when nobody calls it directly"
    c=callers().get((mod,a))
    if not c: return None
    for m,at,k in c:
        kind='thumb' if 'thumb' in k else 'arm'
        if kind=='arm' and raw(m,at,4)[3]>>4!=0xe: continue # called only sometimes: r0 may be from before
        for i in _md[kind].disasm(raw(m,at+4,64),at+4):
            if i.id==0: break
            rd,wr=i.regs_access()
            if i.mnemonic.startswith('b') and i.mnemonic[:3]!='bic': break
            if A.ARM_REG_R0 in rd: return True
            if A.ARM_REG_R0 in wr and i.cc==A.ARM_CC_AL: break
            if i.mnemonic=='pop' or 'pc' in i.op_str: break
    return False
def label(mod,a):
    w=where(a,mod)
    if w and w[1]==a: return funcs[w][2]
    if w: return f'{funcs[w][2]}+{a-w[1]:#x}'
    return f'data_{a:08x}'
def text(mod,a):
    m=mods[mod] if mods[mod].base<=a<mods[mod].base+len(mods[mod].data) else mods['main']
    if not m.base<=a<m.base+len(m.data): return None
    s=m.data[a-m.base:a-m.base+120].split(b'\0')[0]
    if len(s)>=3 and all(32<=c<127 or c in(9,10,13) or c>=0x80 for c in s):
        try: return s.decode('shift_jis')
        except UnicodeDecodeError: return None
def show(name):
    mod,a=byname[name]; s,k,_=funcs[(mod,a)]; l,n=live(mod,a)
    print(f'; {name} ({k}, {s:#x} bytes, {mod}) args read: {sorted("r%d"%x for x in l)} stack words: {n}; a caller reads r0: {result_used(mod,a)}; direct callers: {len(callers().get((mod,a),[]))}')
    I=dis(mod,a); tg={i.operands[0].imm for i in I if i.id and i.mnemonic[0]=='b' and i.operands and i.operands[0].type==A.ARM_OP_IMM and i.mnemonic[:3]!='bic'}
    for i in I:
        c=''
        if i.id and i.mnemonic[0]=='b' and i.mnemonic[:3]!='bic' and i.operands[0].type==A.ARM_OP_IMM and not a<=i.operands[0].imm<a+s:
            t=target(mod,i); 
            if t: li,ns=live(*t); c=f'{funcs[t][2]}  args:{"".join(str(x) for x in sorted(li))}'+(f' +{ns} stack' if ns else '')
        elif i.id and i.mnemonic.startswith('ldr') and i.operands[-1].type==A.ARM_OP_MEM and i.operands[-1].mem.base==A.ARM_REG_PC and not i.operands[-1].mem.index:
            p=(i.address+(8 if k=='arm' else 4)&~3)+i.operands[-1].mem.disp; v=struct.unpack('<I',raw(mod,p,4))[0]; c=f'={v:#x}'
            r=mods[mod].rel.get(p)
            if r: 
                c+=' '+(funcs[(r[2],r[1])][2] if (r[2],r[1]) in funcs else label(mod,v) if v>=0x01ff8000 else '')
                if text(mod,v): c+=' '+repr(text(mod,v))
        print(('L ' if i.address in tg else '  ')+f'{i.address:08x} {i.mnemonic:7} {i.op_str}'+(f'   ; {c}' if c else ''))
if __name__=='__main__':
    import sys
    for n in sys.argv[1:]: show(n); print()
