import sys,collections
r=collections.deque(maxlen=6000)
o=open(sys.argv[1],'w',buffering=1,errors='replace')
for l in sys.stdin.buffer:
    l=l.decode('utf8','replace')
    if l.startswith('[wm] frame'): r.append(l); continue
    o.write(l); r.append(l)
    if 'scene 0x4a' in l: open(sys.argv[1]+'.jam','w').writelines(r)
