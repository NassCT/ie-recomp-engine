#!/bin/bash
# defy.sh DISPLAY: opens the other player's card with a click, challenges; the other accepts with the mouse
DISPLAY=:$1 xdotool mousemove 640 322 click 1; sleep 1.2; DISPLAY=:$1 xdotool key Down; sleep .4; DISPLAY=:$1 xdotool key Return; sleep 1
o=$((191-$1)); DISPLAY=:$o xdotool mousemove 485 160 click 1
