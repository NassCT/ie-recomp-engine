#!/bin/bash
# self.sh NAME SEED "delay jitter loss flags" [env]: two linked games on their own (lab build), without a driver.
# flags: 1 the old wait of the shoot-out, 2 random buttons, 4 without the fix. The four numbers can be changed in run-NAME/cfg while it runs.
T=/tmp/ie-work/tirs-au-but; N=$1; S=$2; CFG=$3; shift 3; W=$T/run-$N; rm -rf $W; mkdir -p $W/a $W/b; echo "$CFG" > $W/cfg
cp ${IE_SAVES:-saves}/ie2-ch04-story3-alius-battus.sav $W/a/game.sav; cp ${IE_SAVES:-saves}/ie2-ch06-story3-sav51-nra-gagne-caravane-veteran.sav $W/b/game.sav
P=$((21000 + $$ % 20000)); : > $W/pid
for s in a b; do [ $s = a ] && L="$P:$((P+1))" R=host || L="$((P+1)):$P" R=join
 (cd $W/$s; exec env NTR_LOG_WM=1 NTR_HEADLESS=1 NTR_FAST=1 NTR_MUTE=1 NTR_SAVE=$W/$s/game.sav NTR_DATA_DIR=$W/$s NTR_WM_LINK=$L NTR_WM_LINK_DELAY=1 NTR_ONLINE_IE2=1 NTR_ONLINE_BOOT_TEST=1 NTR_VERSUS=$R NTR_LIGHT_FRAMES=1-99999999 KICKSELF=1 KICKLAB=$S KICKTRACE=1 KICKCFG=$W/cfg "$@" nice -n 10 ${EXE:-$T/bin/ie2c} > >(python3 $T/ring.py log) 2>&1) & echo $! >> $W/pid; done; wait
