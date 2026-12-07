#!/bin/bash
base=$(git rev-parse --show-toplevel)
cd $base/libraries/LittleFS/src
../../../tools/makewrapper.py  -s ../lib/littlefs/lfs.h -p wrap_lfs -t __isLFSThread -m LFSMutex -q __lfs
cd $base
patch -p1 -R < $base/libraries/LittleFS/src/makewrappers.patch
