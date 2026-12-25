#!/bin/bash
# stop.sh NAME: ends the two games of a run
O=/tmp/ie-work/versus-ie1; cd $O; touch run-$1/stop; sleep 2; timeout 20 ./p.sh run-$1 quit; sleep 2; pkill -f "pair.py serve .*run-$1 " ; true
