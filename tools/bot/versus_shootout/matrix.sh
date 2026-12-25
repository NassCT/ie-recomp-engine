#!/bin/bash
# matrix.sh TAG FLAGS SECONDS SEED "delay jitter loss"...: pairs two at a time, SECONDS each; keeps only the counts
T=/tmp/ie-work/tirs-au-but; cd $T; TAG=$1; F=$2; SEC=$3; SEED=$4; shift 4; i=0
one() { EXE=$T/bin/${B:-ie2f} timeout -s KILL $((SEC+30)) bash self.sh $1 $2 "$3" >/dev/null 2>&1 & sleep $SEC; }
stop() { python3 cmp.py run-$1 > res-$1.txt; { echo "$1 [$2] $(tail -1 res-$1.txt)"; grep -ah "count is kept" run-$1/b/log | wc -l | sed 's/^/   repaired by the host count: /'; grep -ah "HELD" run-$1/b/log | awk '{print $4,$5,$6}' | sort | uniq -c | tr '\n' ';'; echo "film: $(grep -ac 'film is over' run-$1/b/log) goals: $(python3 goals.py run-$1 | head -1)"; } >> matrix.txt; kill $(cat run-$1/pid) 2>/dev/null; }
while [ $# -gt 0 ]; do A=$1; C=$2; shift; [ -n "$C" ] && shift
 n=$TAG$i; m=$TAG$((i+1)); i=$((i+2)); (one $n $((SEED+i)) "$A $F") & sleep 2; [ -n "$C" ] && (one $m $((SEED+i+50)) "$C $F") &
 sleep $((SEC-3)); stop $n "$A"; [ -n "$C" ] && stop $m "$C"; sleep 5
done; echo "done $TAG $(date -u +%T)" >> matrix.txt
