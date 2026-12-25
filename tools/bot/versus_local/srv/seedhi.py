"""seedhi.py WHO NAME SAVE [CART]: a character of my LOCAL database far in the story (the server only takes a first save of
chapter 1): the first upload's row is moved to the save's chapter, then the save itself goes through the normal check."""
import sys, re; from lib import *
who,name,save=sys.argv[1:4]; cart=sys.argv[4] if len(sys.argv)>4 else 'YEEF'
first=os.environ.get('FIRST','/home/user/chapter-saves/'+('ie2-ch01-reload.sav' if cart[0]=='B' else 'ie1-ch01-20261222-014854-1.sav')); chap=int(re.search(r'ch(\d+)',os.path.basename(save))[1])
t=account(who); G=q('ie2' if cart[0]=='B' else 'ie1')
s,l=call("GET","/v1/online/characters"+G,token=t); c=next((c for c in l["characters"] if c['name']==name),None)
if not c:
    s,c=call("POST","/v1/online/characters"+G,{"cartridge":cart,"name":name,"team_name":"Local Eleven","look":1,"slot":1},t); assert s in(200,201),(s,c)
cid=c['id']; call('DELETE',f'/v1/online/characters/{cid}/session',None,t)
def put(path):
    v=sql(f"select coalesce(max(version),0) from online.saves where character_id='{cid}'")
    r=urllib.request.Request(API+f'/v1/online/saves/current?character={cid}',method='PUT',data=open(path,'rb').read())
    for k,x in(('Authorization','Bearer '+t),('Content-Type','application/octet-stream'),('X-Online-Base-Version',v),("X-Legal-Notices","0")): r.add_header(k,x)
    try:
        with urllib.request.build_opener(urllib.request.ProxyHandler({})).open(r) as f: return f.status,f.read()[:200].decode()
    except urllib.error.HTTPError as e: return e.code,e.read().decode()
if sql(f"select count(*) from online.saves where character_id='{cid}'")=='0': print(put(first))
lo,hi=0,60*3600*200
while True:
    mid=(lo+hi)//2
    sql(f"update online.saves set chapter={chap},level=99,members=99,play_frames={mid} where character_id='{cid}'")
    r=put(save)
    if 'regressed' in r[1] and 'play' in r[1]: hi=mid
    elif 'play_time_jump' in r[1]: lo=mid
    elif r[0]==429: time.sleep(5)
    else: print(r); break
