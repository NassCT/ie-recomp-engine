#!/bin/bash
# direct2.sh NAME: IE2, A Feu, B Glace, wireless link between the two games, no server
W=/tmp/ie-work/versus-ie1/run-$1; shift; rm -rf $W; mkdir -p $W
C=/home/user/chapter-saves; nohup nice -n 10 python3 /home/user/ie-recomp/tools/bot/pair.py serve /tmp/ie-work/versus-ie1/ie2bin/ie2 $W $C/ie2-ch04-story3-alius-battus.sav $C/ie2-ch06-story3-sav51-nra-gagne-caravane-veteran.sav NTR_ONLINE_IE2=1 NTR_ONLINE_BOOT_TEST=1 A:NTR_VERSUS=host B:NTR_VERSUS=join B:PAK=/tmp/ie-work/versus-ie1/ie2bin/ie2blizzard.pak "$@" > $W/drv.log 2>&1 &
sleep 5
