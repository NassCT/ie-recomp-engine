"""seed.py WHO GAME SLOT NAME SAVE: puts SAVE as this character's game on the local server (as the launcher's first upload)."""
import sys; from lib import *
who,g,slot,name,save=sys.argv[1:6]; look=int(sys.argv[6]) if len(sys.argv)>6 else 1
t=account(who); c=character(t,name,slot=int(slot),game=g,look=look); cid=c['id']
call('DELETE',f'/v1/online/characters/{cid}/session',None,t)
v=sql(f"select coalesce(max(version),0) from online.saves where character_id='{cid}'")
r=urllib.request.Request(API+f'/v1/online/saves/current?character={cid}'+(('&game=ie2') if g=='ie2' else ''),method='PUT',data=open(save,'rb').read())
r.add_header('Authorization','Bearer '+t); r.add_header('Content-Type','application/octet-stream'); r.add_header('X-Online-Base-Version',v); r.add_header("X-Legal-Notices","0")
try:
    with urllib.request.urlopen(r) as f: print(f.status,f.read()[:300])
except urllib.error.HTTPError as e: print(e.code,e.read())
