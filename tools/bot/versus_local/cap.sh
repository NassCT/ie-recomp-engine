#!/bin/bash
# cap.sh NAME: both windows, one over the other
O=/tmp/ie-work/versus-ie1
for d in 95 96; do DISPLAY=:$d import -window root -crop 1024x576+128+72 +repage $O/c$d.png; done
convert $O/c95.png $O/c96.png -append $O/cap-$1.png
