#!/usr/bin/env python3
"""peek.py RUN: where each of the two games is (guest memory of a running lab pair, read only)"""
import sys,struct,subprocess,os
run=sys.argv[1]
def side(pid,s):
    exe=os.readlink(f'/proc/{pid}/exe'); sym={}
    for l in subprocess.run(['nm','-C',exe],capture_output=True,text=True).stdout.splitlines():
        if l.endswith((' ntr::g_read_pages','::g_lab_play')): sym[l.split('::')[-1]]=int(l.split()[0],16)
    base=int(open(f'/proc/{pid}/maps').readline().split('-')[0],16)
    elf=open(exe,'rb').read(18); pie=elf[16]==3; b=base if pie else 0
    m=open(f'/proc/{pid}/mem','rb',0)
    def host(a,n): m.seek(a); return m.read(n)
    def rd(a,n=4):
        p=struct.unpack('<Q',host(b+sym['g_read_pages']+(a>>12)*8,8))[0]
        return int.from_bytes(host(p+(a&0xfff),n),'little') if p else None
    play=struct.unpack('<I',host(b+sym['g_lab_play'],4))[0]
    pk=lambda a: dict(scene=hex(rd(a+2,1)),state=hex(rd(a+3,1)),n=rd(a+0xC),kind=hex(rd(a+0x1F,1)),h20=hex(rd(a+0x20,2)))
    print(s,'play %x state %x step %x phase %x'%(play,rd(play+8),rd(play+0xC),rd(play+0x4B0)),'then %x kept %x'%(rd(0x02131998),rd(0x021319AC)),'heard',rd(0x0213199C),'orders',rd(0x021319A8),'period',rd(0x020CA3FF,1),'goals',rd(0x020CA408,1),rd(0x020CA409,1),'clock',rd(0x020CA380))
    print('   said',pk(0x020C4AE0),'host said',pk(0x020C7500),'guest said',pk(0x020C75F0))
if len(sys.argv)>2:
    import time
    def rdr(pid):
        exe=os.readlink(f'/proc/{pid}/exe'); sym={}
        for l in subprocess.run(['nm','-C',exe],capture_output=True,text=True).stdout.splitlines():
            if l.endswith((' ntr::g_read_pages','::g_lab_play')): sym[l.split('::')[-1]]=int(l.split()[0],16)
        b=int(open(f'/proc/{pid}/maps').readline().split('-')[0],16) if open(exe,'rb').read(18)[16]==3 else 0
        m=open(f'/proc/{pid}/mem','rb',0)
        def rd(a):
            m.seek(b+sym['g_read_pages']+(a>>12)*8); p=struct.unpack('<Q',m.read(8))[0]; m.seek(p+(a&0xfff)); return struct.unpack('<I',m.read(4))[0]
        m.seek(b+sym['g_lab_play']); play=struct.unpack('<I',m.read(4))[0]
        return lambda: tuple(hex(rd(x)) for x in (play+8,play+0xC,play+0x4B0,play+0x4B8,0x02131998,0x021319A8,0x02131994))
    P=[rdr(p) for p in open(run+'/pid').read().split()]; last=[None,None]; t0=time.time()
    while time.time()-t0<float(sys.argv[2]):
        for i in (0,1):
            v=P[i]()
            if v!=last[i]: last[i]=v; print('%.3f'%(time.time()-t0),'ab'[i],*v)
        time.sleep(0.002)
    sys.exit()
for pid,s in zip(open(run+'/pid').read().split(),'ab'): side(pid,s)
