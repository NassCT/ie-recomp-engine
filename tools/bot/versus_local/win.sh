#!/bin/bash
# win.sh NAME [env]: the two games in real windows on :95 and :96, on the local server; keep.sh NAME keeps them running
S=/tmp/ie-work/versus-ie1; W=$1; shift
bash $S/srv/two.sh $W A:NTR_VERSUS=none B:NTR_VERSUS=none A:NTR_CONFIG=$S/srv/fr-a.ini B:NTR_CONFIG=$S/srv/fr-b.ini NTR_3D_SCALE=1 A:NTR_WINDOW=1 B:NTR_WINDOW=1 A:DISPLAY=:95 B:DISPLAY=:96 A:SDL_VIDEODRIVER=x11 B:SDL_VIDEODRIVER=x11 A:NTR_WINDOW_SIZE=1024x576 B:NTR_WINDOW_SIZE=1024x576 "$@"
