# Dolphin probe module: a shared library loaded by Dolphin's ProbeHost ($DOLPHIN_PROBE).
# Standalone project so it builds outside the engine's tree:
#   cmake -S probes/dolphin -B build-dolphin -G Ninja && ninja -C build-dolphin
# (Melee's probe takes tools/padrouter's CPU commands in a verify session: prcpu.c and the router's wire formats; both
# probes ask the router for each match tick's pads, the tick lock: dlock.c over padlock.c.)
cmake_minimum_required(VERSION 3.20)
project(dprobe C)
set(CMAKE_C_STANDARD 11)
set(SM_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)
add_library(dprobe MODULE dprobe.c dlock.c melee_probe.c brawl_probe.c ${SM_ROOT}/tools/padrouter/prcpu.c
            ${SM_ROOT}/engine/frontend/padlink.c ${SM_ROOT}/engine/frontend/padlock.c)
target_include_directories(dprobe PRIVATE ${SM_ROOT}/tools/padrouter ${SM_ROOT}/engine/frontend ${SM_ROOT}/engine/session)
target_compile_options(dprobe PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter -fvisibility=hidden)
