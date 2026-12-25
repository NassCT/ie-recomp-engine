import pickle,struct,sys,re
from capstone import *
M=pickle.load(open('/tmp/ie-work/match-deux/re-ie2fr.pkl','rb'))
md=Cs(CS_ARCH_ARM,CS_MODE_ARM); pat=sys.argv[1]; mods=sys.argv[2].split(',') if len(sys.argv)>2 else ['ov001']
for mn in mods:
    m=M[mn]
    for ad,s,t,n in m['fs']:
        if t: continue
        d=m['data'][ad-m['base']:ad-m['base']+s]
        for off in range(0,s-3,4):
            for i in md.disasm(d[off:off+4],ad+off):
                if re.search(pat,i.mnemonic+' '+i.op_str): print(mn,hex(ad),hex(i.address),i.mnemonic,i.op_str)
