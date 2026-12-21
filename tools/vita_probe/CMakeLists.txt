# A tiny Vita eboot for staged device checks (docs/port/vita.md, "Staged device runs"): it only
# writes ux0:data/khrevita/probe.txt with sceIo (open, write, sync, close per line), reports free
# memory and exits. Put it over ux0:app/KHRV00001/eboot.bin to test the installed app's SFO and
# memory mode without the game. Build: tools/vita.sh run sh -c 'cmake -S tools/vita_probe -B
# build/vita_probe -G Ninja -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake && ninja -C build/vita_probe'
cmake_minimum_required(VERSION 3.16)
project(khrevita_probe C)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
add_executable(probe main.c)
target_compile_options(probe PRIVATE -O1 -Wall)
target_link_libraries(probe PRIVATE SceIofilemgr_stub SceKernelThreadMgr_stub)
vita_create_self(eboot.bin probe UNSAFE)
