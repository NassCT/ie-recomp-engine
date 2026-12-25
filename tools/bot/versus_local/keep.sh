#!/bin/bash
O=/tmp/ie-work/versus-ie1; rm -f $O/run-$1/stop
while [ ! -f $O/run-$1/stop ] && $O/p.sh run-$1 "$(cat $O/run-$1/do 2>/dev/null || echo w ${KW:-60})" >/dev/null 2>&1; do :; done
