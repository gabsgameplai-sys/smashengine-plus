#!/bin/zsh
# mkvs.sh LOG FS N OUTDIR NAME: the vertex program of the draws of fragment shader FS with index count N in an Eden draw log (EDEN_DRAWLOG_FS):
# its dumped SPIR-V (~/.local/share/eden/dump, run_probe.py --dump-shaders) decompiled with spirv-cross, turned into C++ (glsl2c.py) and built
# with harness.cpp into OUTDIR/NAME. The decompiled program and the binary are game-derived: OUTDIR may be inside or outside the repo (scratch / cache drive).
L=$1; FS=$2; N=$3; O=$4; NAME=$5
H=${0:A:h}
VS=$(grep -m1 -E "fs=${FS}[0-9a-f]* n=${N} " $L | grep -o 'vsb=[0-9a-f]*' | cut -d= -f2)
echo "vs $VS"
mkdir -p $O
spirv-cross --vulkan-semantics ~/.local/share/eden/dump/01006a800016e000_$VS.spv > $O/$VS.glsl || exit 1
python3 $H/glsl2c.py $O/$VS.glsl $O/$NAME.cpp && c++ -O1 -std=c++17 -w -I$H -o $O/$NAME $H/harness.cpp $O/$NAME.cpp && echo built $O/$NAME
