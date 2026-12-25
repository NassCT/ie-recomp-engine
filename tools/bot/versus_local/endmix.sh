#!/bin/bash
# end.sh RUN CLOCKADDR GOALADDR [nogoal]: bots, the clock written once a period, one goal written
D=/tmp/ie-work/versus-ie1; cd $D; o=; T=${T:-100}; t0=$(date +%s)
while [ $(($(date +%s)-t0)) -lt $T ]; do
 grep -aq "back in the world" $1/a/log && break
 n=$(grep -a "\] period" $1/a/log | tail -n 1); C=
 [ "$n" != "$o" ] && case "$n" in *"period 1,"*|*"period 4,"*|*"period 7,"*|*"period 10,"*) C="a poke $2 a0d20000a0d20000; b poke $B2 a0d20000a0d20000;"; [ -n "$4" ] || C="a poke $3 01; b poke $B3 01; $C";; esac; o=$n
 timeout 60 ./p.sh $1 "$C bot 150" >/dev/null
done
for g in a b; do echo $g; grep -ah "\] period\|back in the world\|time is up\|over:" $1/$g/log | tail -n 8; done
