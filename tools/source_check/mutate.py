#!/usr/bin/env python3
"""Is check.py able to see a mistake? Puts one small mistake at a time in functions already found, and counts those it sees."""
import sys,re,os,random,signal,tempfile,shutil
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import check
SW=[(r'(?<![<>=!+\-*/&|])<(?![<=])','<='),(r'==','!='),(r'!=','=='),(r'&&','||'),(r'\|\|','&&'),(r'(?<=[\w)\]]) \+ (?=[\w(])',' - '),(r'(?<=[\w)\]]) - (?=[\w(])',' + '),(r'>>','<<'),(r'\+= ','-= '),(r'\|= ','&= ')]
def main(files,per):
    random.seed(1); seen=missed=same=0; t=tempfile.mkdtemp()
    for f in files:
        s=open(f).read(); n=os.path.basename(f); m=re.search(r'\b'+n[:-2]+r'\s*\([^;{]*\)\s*\{',s); at=m.end(); body=s[at:]; o=[]
        code=re.sub(r'//[^\n]*|/\*.*?\*/|"[^"]*"',lambda k:' '*len(k[0]),body,flags=re.S)
        for a,b in SW: o+=[(k.start(),k.end(),b) for k in re.finditer(a,code)]
        o+=[(k.start(),k.end(),str(int(k[0],0)+1)) for k in re.finditer(r'(?<![\w.])(0x[0-9a-fA-F]+|\d+)(?![\w.])',code)]
        for a,b,r in random.sample(o,min(per,len(o))):
            p=f'{t}/{n}'; open(p,'w').write(s[:at]+body[:a]+r+body[b:]); x=check.check(p,300)
            if not x['ok'] and 'compile' in x['why']: continue
            if x['ok']: missed+=1; print('NOT SEEN',n,repr(body[max(0,a-40):b+20]),'->',r,x['covered'],flush=True)
            else: seen+=1
    print('seen',seen,'not seen',missed)
main(sys.argv[2:],int(sys.argv[1]))
