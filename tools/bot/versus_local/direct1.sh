#!/bin/bash
# direct1.sh NAME: IE1, wireless link between the two games, no server. EXEA/EXEB, SA/SB
W=/tmp/ie-work/versus-ie1/run-$1; shift; rm -rf $W; mkdir -p $W
C=/home/user/chapter-saves; nohup nice -n 5 python3 /home/user/ie-recomp/tools/bot/pair.py serve ${EXE:-/tmp/ie-work/versus-ie1/ie1bin/ie1} $W ${SA:-$C/ie1-ch09-ie1-pg00-ch9.sav} ${SB:-$C/ie1-ch10-ie1-pg05-ch10.sav} NTR_ONLINE_BOOT_TEST=1 A:NTR_VERSUS=host B:NTR_VERSUS=join "$@" > $W/drv.log 2>&1 &
sleep 5
