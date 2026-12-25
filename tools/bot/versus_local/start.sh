#!/bin/bash
# start.sh NAME [env]: the two windows, ready in the world
O=/tmp/ie-work/versus-ie1; n=$1; shift
bash $O/win.sh $n "$@" >/dev/null 2>&1; (setsid nohup $O/keep.sh $n >/dev/null 2>&1 &)
for i in $(seq 40); do grep -aq "in the world (" $O/run-$n/a/log && grep -aq "in the world (" $O/run-$n/b/log && break; sleep 1; done; sleep 4
