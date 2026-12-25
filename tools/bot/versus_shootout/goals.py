#!/usr/bin/env python3
"""goals.py RUN: every change of the score of normal and extra time, on both sides, in order"""
import re,sys
def side(s):
    r=[]
    for l in open(f'{sys.argv[1]}/{s}/log',errors='replace'):
        m=re.search(r'\[goal\] f(\d+) GOALS (\d+) (\d+) period (\d+) clock (\d+)',l)
        if m: r.append(tuple(map(int,m.groups())))
    return r
A,B=side('a'),side('b'); n=min(len(A),len(B)); bad=[(a,b) for a,b in zip(A,B) if a[1:4]!=b[1:4]]
per={}
for a in A[:n]: per[a[3]]=per.get(a[3],0)+1
late=[b[0]-a[0] for a,b in zip(A,B)]
print('score changes: host',len(A),'guest',len(B),'compared',n,'different',len(bad),'| by period',per,'| guest later by',(min(late),max(late)) if late else None,'frames'); print(*bad[:5],sep='\n')
