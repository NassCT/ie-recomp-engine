#!/bin/bash
# two.sh W [extra env]: two games on the local server; A challenges B
S=/tmp/ie-work/versus-ie1; cd $S/srv; W=$S/run-$1; shift
CA=${SA:-/home/user/chapter-saves/ie1-ch09-ie1-pg00-ch9.sav} CB=${SB:-/home/user/chapter-saves/ie1-ch10-ie1-pg05-ch10.sav}
[ -z "$SEED" ] || { python3 seedhi.py demo-a DemoUn $CA; python3 seedhi.py demo-b DemoDeux $CB; }
for x in a:48350:DemoUn b:48360:DemoDeux; do IFS=: read w p n <<< $x
  [ -f side-$w.pid ] && kill $(cat side-$w.pid) 2>/dev/null; rm -f cut-demo-$w; sleep .3
  setsid nohup python3 side.py demo-$w ie1 $p 1 $n > side-$w.log 2>&1 & echo $! > side-$w.pid; done; sleep 3; cat side-?.log
t(){ python3 -c "
from lib import *
t=account('$1'); c=character(t,'$2',slot=1,game='ie1'); print(c['id'],ticket(t,c['id'],'ie1'))" | tail -1; }
read IA TA <<< $(t demo-a DemoUn); read IB TB <<< $(t demo-b DemoDeux)
rm -rf $W; mkdir -p $W; cd /home/user/ie-recomp
env NTR_ONLINE_TICKET_KEY=0123456789abcdef0123456789abcdef nohup nice -n 10 python3 tools/bot/pair.py serve ${EXE:-$S/ie1bin/ie1} $W $CA $CB FREE=${FREE:-60} \
 A:NTR_ONLINE_SERVER=ws://127.0.0.1:48351/v1/online/ws B:NTR_ONLINE_SERVER=ws://127.0.0.1:48361/v1/online/ws A:NTR_ONLINE_TICKET=$TA B:NTR_ONLINE_TICKET=$TB \
 A:NTR_ONLINE_SOCIAL_URL=http://127.0.0.1:48350/social B:NTR_ONLINE_SOCIAL_URL=http://127.0.0.1:48360/social A:NTR_ONLINE_TICKET_URL=http://127.0.0.1:48350/ticket B:NTR_ONLINE_TICKET_URL=http://127.0.0.1:48360/ticket \
 A:NTR_VERSUS=challenge:$IB B:NTR_VERSUS=accept "$@" > $W/drv.log 2>&1 &
sleep 4
