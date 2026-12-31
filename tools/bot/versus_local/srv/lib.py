"""Local tests only: accounts, characters, tickets and a small WebSocket client for the server on 127.0.0.1:48340."""
import base64, json, os, socket, struct, subprocess, sys, threading, time, urllib.request, urllib.error
API = "http://127.0.0.1:48340"; DB = "postgres://postgres:postgres@localhost:5432/versus_ie1_night"
PASSWORD = "local-Test-pass-4729"
def call(method, path, body=None, token=None, raw=False):
    r = urllib.request.Request(API + path, method=method, data=None if body is None else json.dumps(body).encode())
    if body is not None: r.add_header("Content-Type", "application/json")
    if token: r.add_header("Authorization", "Bearer " + token)
    r.add_header("X-Legal-Notices", "0")
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    try:
        with opener.open(r) as f: b = f.read(); s = f.status
    except urllib.error.HTTPError as e: b = e.read(); s = e.code
    return s, (json.loads(b) if b and b[:1] in b"{[" else b)
def sql(q): return subprocess.run(["psql", DB, "-Atc", q], capture_output=True, text=True, check=True).stdout.strip()
def account(who, birth=1995):
    """Token of the local account who@example.org (made and confirmed when missing)."""
    mail = f"{who}@example.org"; cache = f"tok-{who}"
    if os.path.exists(cache) and time.time() - os.path.getmtime(cache) < 3000:
        t = open(cache).read()
        if call("GET", "/v1/me", token=t)[0] == 200: return t
    if not sql(f"select 1 from account.accounts where email='{mail}'"):
        print("register", call("POST", "/v1/auth/register", {"email": mail, "password": PASSWORD, "birth_year": birth, "locale": "fr"}))
        time.sleep(.3); sql(f"update account.accounts set email_verified_at=now() where email='{mail}'"); 
    while True:
        s, t = call("POST", "/v1/auth/login", {"email": mail, "password": PASSWORD, "device_name": who, "platform": "linux"})
        if s != 429: break
        time.sleep(13)
    assert s == 200, (s, t); open(cache, "w").write(t["access_token"])
    call("POST", "/v1/account/consents", {"doc_kind": "terms", "doc_version": "2026-12-23"}, t["access_token"])
    call("POST", "/v1/account/consents", {"doc_kind": "privacy", "doc_version": "2026-12-23"}, t["access_token"])
    return t["access_token"]
def character(tok, name, team="Local Eleven", look=1, slot=1, avatar=None, game="ie1"):
    s, l = call("GET", "/v1/online/characters"+q(game), token=tok)
    for c in l["characters"]:
        if c.get("slot") == slot and c.get("cartridge","")[:1] == ("B" if game=="ie2" else "Y"): return c
    s, c = call("POST", "/v1/online/characters"+q(game), {"cartridge": "BEEF" if game=="ie2" else "YEEF", "name": name, "team_name": team, "look": look, "slot": slot, **({"avatar": avatar} if avatar else {})}, tok)
    assert s in (200, 201), (s, c); return c
def q(game): return "?game=ie2" if game=="ie2" else ""
def ticket(tok, char=None, game="ie1", cart="BEEF"):
    s, t = call("POST", "/v1/online/ticket" + (f"?character={char}" if char else ""), {"cartridge":cart} if game=="ie2" else {}, tok); assert s == 200, (s, t); return t["ticket"]
class WS:
    def __init__(self, tok, char=None, log=None):
        self.s = socket.create_connection(("127.0.0.1", 48340)); self.log = log; self.inbox = []; self.lock = threading.Lock()
        k = base64.b64encode(os.urandom(16)).decode()
        self.s.sendall(f"GET /v1/online/ws HTTP/1.1\r\nHost: 127.0.0.1:48340\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: {k}\r\nSec-WebSocket-Version: 13\r\n\r\n".encode())
        b = b""
        while b"\r\n\r\n" not in b: b += self.s.recv(1)
        assert b" 101 " in b, b
        self.send(type="hello", protocol_version=2, ticket=ticket(tok, char), engine_version="test")
        threading.Thread(target=self.reader, daemon=True).start()
    def frame(self, op, d):
        m = os.urandom(4); n = len(d); h = bytes([0x80 | op]) + (bytes([0x80 | n]) if n < 126 else bytes([0x80 | 126]) + struct.pack(">H", n))
        with self.lock: self.s.sendall(h + m + bytes(c ^ m[i & 3] for i, c in enumerate(d)))
    def send(self, **k): self.frame(1, json.dumps(k).encode())
    def rx(self, n):
        b = b""
        while len(b) < n:
            c = self.s.recv(n - len(b))
            if not c: raise EOFError
            b += c
        return b
    def reader(self):
        try:
            while True:
                a, n = self.rx(2); op = a & 15; n &= 127
                if n == 126: n, = struct.unpack(">H", self.rx(2))
                elif n == 127: n, = struct.unpack(">Q", self.rx(8))
                d = self.rx(n)
                if op == 9: self.frame(10, d)
                elif op == 1:
                    m = json.loads(d); self.inbox.append(m)
                    if self.log and m["type"] not in ("player_moved", "pong"): print(self.log, json.dumps(m)[:300], flush=True)
        except (EOFError, OSError) as e:
            if self.log: print(self.log, "closed", flush=True)
    def wait(self, kind, t=5, **match):
        end = time.time() + t
        while time.time() < end:
            for m in list(self.inbox):
                if m["type"] == kind and all(m.get(k) == v for k, v in match.items()): self.inbox.remove(m); return m
            time.sleep(.05)
        return None
