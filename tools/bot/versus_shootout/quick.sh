#!/bin/bash
# quick.sh OUT: lab copy of the sources, only the five changed files compiled one at a time, then linked beside the clean build
set -e
T=/tmp/ie-work/tirs-au-but; W=.; B=$W/build/cmake-rel-ie2fr
rm -rf $T/labtree; mkdir -p $T/labtree/runtime $T/obj; cp -r $W/runtime/src $T/labtree/runtime/src; cd $T/labtree; python3 $T/lab.py
F=$(grep -h "^CXX_FLAGS\|^CXX_DEFINES\|^CXX_INCLUDES" $B/runtime/CMakeFiles/ntr-runtime.dir/flags.make | sed 's/^[A-Z_]* = //' | tr '\n' ' ')
cp $B/runtime/libntr-runtime.a $T/obj/libntr-runtime.a
for f in versus wm_link button_play gpu2d gpu3d arm7_wm; do eval nice -n 10 g++ $F -c runtime/src/$f.cpp -o $T/obj/$f.cpp.o 2>&1 | grep -E "error" || true; done
ar r $T/obj/libntr-runtime.a $T/obj/*.cpp.o
cd $B/game; eval nice -n 10 $(sed "s#[^ ]*libntr-runtime.a#$T/obj/libntr-runtime.a#g; s#-o ie2 #-o $T/bin/$1 #" CMakeFiles/ie2.dir/link.txt)
ls -la $T/bin/$1
