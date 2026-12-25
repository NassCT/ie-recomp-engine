"""side.py WHO GAME PORT SLOT NAME: the launcher's part for one player (friends, tickets), and a relay to the server on PORT+1
which goes silent while the file cut-WHO exists (network lost without a word)."""
import sys, select
from lib import *
from http.server import *
WHO,GAME,PORT,SLOT,NAME=sys.argv[1],sys.argv[2],int(sys.argv[3]),int(sys.argv[4]),sys.argv[5]
TEAM=sys.argv[6] if len(sys.argv)>6 else 'FC Rivage'; LOOK=int(sys.argv[7]) if len(sys.argv)>7 else 1
def tok(): return account(WHO)
def me(): return character(tok(),NAME,TEAM,LOOK,SLOT,game=GAME)
CUT=f'cut-{WHO}'
class H(BaseHTTPRequestHandler):
    protocol_version="HTTP/1.1"
    def log_message(s,*a): pass
    def out(s,c,o):
        b=json.dumps(o).encode(); s.send_response(c); s.send_header('Content-Length',str(len(b))); s.send_header("Connection","close"); s.end_headers(); s.close_connection=True; s.wfile.write(b)
    def cut(s):
        if os.path.exists(CUT): s.out(503,{'error':{'code':'offline'}}); return True
    def do_GET(s):
        if s.cut(): return
        t=tok()
        if 'ticket' in s.path:
            c=me(); r=ticket(t,c['id'],GAME); print('ticket',flush=True); return s.out(200,{'ticket':r})
        _,f=call('GET','/v1/online/friends'+q(GAME),token=t); st,cl=call('GET','/v1/online/clubs/me'+q(GAME),token=t); _,b=call('GET','/v1/online/blocks',token=t)
        s.out(200,{**f,'club':cl if st==200 else None,'blocked':[x['character_id'] for x in b['blocked'] if x.get('character_id')]})
    def do_POST(s):
        a=json.loads(s.rfile.read(int(s.headers['Content-Length'])))
        if s.cut(): return
        t=tok(); print(a,flush=True); k=a['action']; g=q(GAME)
        if k=='friend': r=call('POST','/v1/online/friends/requests'+g,{'target_character_id':a['character_id']},t)
        elif k=='accept': r=call('POST',f"/v1/online/friends/{a['id']}/accept"+g,None,t)
        elif k in('decline','remove'): r=call('DELETE',f"/v1/online/friends/{a['id']}"+g,None,t)
        elif k=='block': r=call('POST','/v1/online/blocks'+g,{'target_character_id':a['character_id']},t)
        elif k=='report': r=call('POST','/v1/reports'+g,{'target_character_id':a['character_id'],'category':a['category'],'reason':'Reported from the game: '+a['category'],'message_excerpt':a.get('excerpt'),'channel':a.get('channel')},t)
        print(r,flush=True); ok=r[0]<300; s.out(200 if ok else r[0],{} if ok else r[1] if isinstance(r[1],dict) else {'error':{'code':'bad'}})
N=[0,0]
def tell():
    while True: time.sleep(10); open(f'bytes-{WHO}','a').write(f'{int(time.time())} {N[0]} {N[1]}\n')
import heapq, random
LAT,JIT,LOSS=[float(x) for x in os.environ.get('NET','0,0,0').split(',')]  # one way ms, +- ms, % of packets sent again
def pump(c):
    u=socket.create_connection(('127.0.0.1',48340)); q=[]; last={c:0,u:0}; n=0
    for x in (c,u): x.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    try:
        while True:
            if os.path.exists(CUT): time.sleep(.1); continue
            now=time.time(); wait=.1
            while q and q[0][0]<=now: _,_,x,d=heapq.heappop(q); x.sendall(d)
            if q: wait=max(0,min(.1,q[0][0]-now))
            r,_,_=select.select([c,u],[],[],wait)
            for x in r:
                d=x.recv(65536)
                if not d: print('closed by','game' if x is c else 'server',len(q),'waiting',N,flush=True)
                if not d:  # what was on its way still arrives
                    for at,_,to,d in sorted(q):
                        time.sleep(max(0,at-time.time()))
                        if to is not x: to.sendall(d)
                    return
                N[x is u]+=len(d); to=u if x is c else c
                at=time.time()+max(0,LAT+random.uniform(-JIT,JIT))/1000
                if random.random()*100<LOSS: at+=.2+LAT*2/1000   # TCP: sent again after its time-out, what follows waits
                last[to]=at=max(at,last[to]); n+=1; heapq.heappush(q,(at,n,to,d))
    except OSError as e: print('relay',repr(e),flush=True)
    finally: c.close(); u.close()
def relay():
    l=socket.create_server(('127.0.0.1',PORT+1))
    while True:
        c,_=l.accept(); print('link',time.time(),flush=True); threading.Thread(target=pump,args=(c,),daemon=True).start()
if __name__=='__main__':
    print('character',me()['id'],flush=True); threading.Thread(target=tell,daemon=True).start(); threading.Thread(target=relay,daemon=True).start()
    ThreadingHTTPServer(('127.0.0.1',PORT),H).serve_forever()
