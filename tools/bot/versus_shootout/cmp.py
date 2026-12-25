#!/usr/bin/env python3
"""cmp.py RUN [-v]: the kicks of the shoot-out, side by side (host a, guest b)"""
import re,sys
W=sys.argv[1]; V='-v' in sys.argv
def side(s):
    out=[]; res=None; cfg='start'; seq=[]
    for l in open(f'{W}/{s}/log',errors='replace'):
        m=re.search(r'\[kick\] f(\d+) CONFIG (.*)',l)
        if m: cfg=m[2]; continue
        m=re.search(r'\[kick\] f(\d+) resolved \| .*cells (\d) (\d) ready.*cells (\d) (\d) who (\d+) (\d+)',l)
        if m: res=(int(m[1]),(int(m[4]),int(m[5])),(int(m[2]),int(m[3])),int(m[6])); continue
        m=re.search(r'\[kick\] f(\d+) RESULT (\d) from (\w+) \| score (\d+) (\d+) r(\d+) now (\d) (\d)',l)
        if m:
            f,r,lr,a,b,rd,x,y=int(m[1]),int(m[2]),m[3],*map(int,m.groups()[3:])
            out.append(dict(f=f,r=r,lr=lr[-7:],goals=(a,b),round=max(rd,1),slot=1 if x else 0,twice=bool(y),res=res,cfg=cfg)); res=None
    return out
A,B=side('a'),side('b'); n=min(len(A),len(B)); bad=0; tot={}
for i in range(n):
    a,b=A[i],B[i]; ok=a['r']==b['r'] and (a['round'],a['slot'])==(b['round'],b['slot'])
    cells=a['res'] and b['res'] and a['res'][1]==b['res'][1]
    c=tot.setdefault(a['cfg'],[0,0,0,0,0]); c[0]+=1; c[1]+=not ok; c[2]+=not cells; c[3]+=a['twice'] or b['twice'] or not a['res'] or not b['res']
    c[4]+=bool(a['res'] and (a['r']==1)!=(a['res'][1][0]!=a['res'][1][1]))
    if V or not ok or not cells or a['twice'] or b['twice']: print(i+1,'OK ' if ok else 'BAD',a,'\n        ',b)
print('host',len(A),'guest',len(B)); 
for k,v in tot.items(): print(f'delay/jitter/loss/old {k}: kicks {v[0]}, different {v[1]}, cells different {v[2]}, twice or without choice {v[3]}, host result against its cells {v[4]}')
