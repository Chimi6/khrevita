# Native 32-bit Linux build of the game's C (see docs/port/link.md).
#   tools/container.sh run cmake -S . -B build/linux -G Ninja
#   tools/container.sh run ninja -C build/linux
# PS Vita build (VitaSDK's toolchain file; docs/port/vita.md):
#   tools/vita.sh build
# armhf Linux build, run under qemu-user (tools/arm/armhf.cmake; docs/port/arm.md):
#   tools/arm.sh build
cmake_minimum_required(VERSION 3.20)
project(khrevita C CXX ASM)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
# KHR_ARM: the ARM builds (the Vita, armhf Linux) share the ARM flags, context switch and division
if(VITA OR CMAKE_SYSTEM_PROCESSOR MATCHES "^arm")
  set(KHR_ARM ON)
endif()
if(NOT VITA AND KHR_ARM)
  set(KHR_ARM_LINUX ON)
  # the Vita's addresses (bit 31 set everywhere); OFF: Linux's own, below 0x80000000
  option(KHR_ARM_HIGH "armhf: link at 0x81000000 and map the stacks high, as on the Vita" ON)
  set(KHR_LINUX_LIBDIR /usr/lib/arm-linux-gnueabihf)
else()
  set(KHR_LINUX_LIBDIR /usr/lib)
endif()
if(VITA)
  include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
else()
find_package(PkgConfig REQUIRED)
set(ENV{PKG_CONFIG_PATH} "/usr/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}")
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
# GL ES 2 for the 3D and the window (the Vita's vitaGL offers the same API); EGL for an offscreen context
# (the 32-bit libraries in /usr/lib: CMake would otherwise look in lib64 first)
set_property(GLOBAL PROPERTY FIND_LIBRARY_USE_LIB64_PATHS FALSE)
find_library(KHR_GLES2_LIB NAMES GLESv2 PATHS ${KHR_LINUX_LIBDIR} NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED)
find_library(KHR_EGL_LIB NAMES EGL PATHS ${KHR_LINUX_LIBDIR} NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED)
endif()

set(KHR_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
set(KHR_DECOMP ${KHR_ROOT}/external/kh-recoded-decomp CACHE PATH "decomp checkout")
set(KHR_GEN ${CMAKE_BINARY_DIR}/gen)
set(KHR_PATCHED ${CMAKE_BINARY_DIR}/patched)
if(VITA)
  # Where it was built is nobody's business: asserts in third-party code name their file.
  add_compile_options(-ffile-prefix-map=${KHR_ROOT}/=)
endif()
set(KHR_LINK ${CMAKE_BINARY_DIR}/link)
set(KHR_REDIRECT ${KHR_GEN}/redirect)

# The file list comes from the decomp's registries; regenerate when they change.
execute_process(
  COMMAND ${Python3_EXECUTABLE} -m tools.gen cmake --decomp ${KHR_DECOMP} --build ${KHR_GEN}
          --survey ${KHR_ROOT}/build/gen/compile_survey.json --cxx
  WORKING_DIRECTORY ${KHR_ROOT}
  RESULT_VARIABLE gen_result)
if(NOT gen_result EQUAL 0)
  message(FATAL_ERROR "python3 -m tools.gen cmake failed")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  ${KHR_DECOMP}/matches.json ${KHR_DECOMP}/data_matches.json
  ${KHR_ROOT}/tools/gen/cmake.py ${KHR_ROOT}/tools/gen/redirect.py
  ${KHR_ROOT}/tools/gen/hwaddr.py ${KHR_ROOT}/build/gen/compile_survey.json)
file(GLOB_RECURSE khr_patches CONFIGURE_DEPENDS ${KHR_ROOT}/port/patches/*.patch)
include(${KHR_GEN}/game_units.cmake)

# DS layout and mwcc char/overflow/common rules. No -malign-double: mwcc lays
# structs out by ATPCS, where 64-bit members (u64, double) are 4-aligned, which is
# also the i386 System V rule (the decomp's offsets assume it: e.g. ov052/ov053's
# actor has a u64 at 0x9ac; docs/port/build.md).
# The Vita (ARM EABI): enums are int-sized as under mwcc (the EABI's default is the smallest
# type), and every struct is returned through memory as on i386 (the EABI returns structs of
# up to 4 bytes in r0; the decomp spells some routines both ways). 64-bit members are
# 4-aligned by the redirect pass (tools/gen/redirect.py).
# armhf Linux: the same flags, and the Vita compiler's CPU defaults (arm-vita-eabi-gcc: armv7-a+simd,
# NEON, Thumb-2, tuned for the Cortex-A9; Debian's armhf GCC defaults to VFPv3-D16).
if(VITA)
  set(KHR_ARCH_FLAGS -fno-short-enums -fpcc-struct-return)
  set(KHR_NOPIE)
elseif(KHR_ARM_LINUX)
  set(KHR_ARCH_FLAGS -fno-short-enums -fpcc-struct-return -march=armv7-a+simd -mfpu=neon -mfloat-abi=hard
      -mthumb -mtune=cortex-a9)
  set(KHR_NOPIE -fno-pie)
else()
  # SSE arithmetic: IEEE single and double as the DS's soft-float and the ARM builds' VFP compute them
  # (x87's extended precision drew some 3D pixels differently from the armhf build: docs/port/arm.md)
  set(KHR_ARCH_FLAGS -m32 -msse2 -mfpmath=sse)
  set(KHR_NOPIE -fno-pie)
endif()
set(KHR_GAME_FLAGS ${KHR_ARCH_FLAGS} -fsigned-char -fno-strict-aliasing -fwrapv -fno-aggressive-loop-optimizations -fcommon
    ${KHR_NOPIE} -O2 -g -w)
# Checking builds (docs/port/sanitize.md), x86 Linux only (KHR_CALLTRACE on armhf too, to compare the two). Each goes in a build directory of its own.
#   KHR_SANITIZE=address,undefined   the sanitizers, for the game and the port, reporting and going on
#   KHR_AUTO_INIT=pattern|zero       what uninitialised locals hold; two builds compared show the reads of them
#   KHR_CALLTRACE=ON                 the game's indirect calls recorded (port/runtime/khr_calltrace.c)
#   KHR_SAN_LIBDIR=<dir>             libasan.so/libubsan.so when they are not installed (tools/sansweep.py libs)
set(KHR_SANITIZE "" CACHE STRING "sanitizers for a checking build: address, undefined or address,undefined")
set(KHR_AUTO_INIT "" CACHE STRING "-ftrivial-auto-var-init for a checking build: pattern or zero")
option(KHR_CALLTRACE "record the game's indirect calls (checking build)" OFF)
set(KHR_SAN_LIBDIR "" CACHE PATH "folder with the i686 libasan.so and libubsan.so, if not installed")
set(KHR_SAN_PORT_FLAGS)
set(KHR_SAN_LINK)
string(REPLACE "," ";" khr_san_list "${KHR_SANITIZE}")
if("address" IN_LIST khr_san_list)
  # the game's data sits in module images at DS offsets: no red zones between its globals
  list(APPEND KHR_GAME_FLAGS -fsanitize=address -fsanitize-recover=address --param=asan-globals=0
       -fno-omit-frame-pointer -DKHR_ASAN=1)
  list(APPEND KHR_SAN_PORT_FLAGS -fsanitize=address -fsanitize-recover=address -fno-omit-frame-pointer -DKHR_ASAN=1)
  list(APPEND KHR_SAN_LINK -fsanitize=address)
endif()
if("undefined" IN_LIST khr_san_list)
  # Division by zero has the DS's result (host/linux/div_fixup.c) and signed overflow wraps (-fwrapv) in
  # every build; shifts, bounds, alignment, NULL, object sizes and float conversions are checked.
  set(khr_ubsan -fsanitize=undefined -fsanitize=float-cast-overflow -fno-sanitize=integer-divide-by-zero
      -fno-sanitize=vptr -fno-sanitize=shift-base # GCC shifts negative values as the DS does
      -fsanitize-recover=undefined,float-cast-overflow)
  list(APPEND KHR_GAME_FLAGS ${khr_ubsan} -fno-omit-frame-pointer)
  list(APPEND KHR_SAN_PORT_FLAGS ${khr_ubsan} -fno-omit-frame-pointer -DKHR_UBSAN=1)
  list(APPEND KHR_SAN_LINK -fsanitize=undefined)
endif()
if(KHR_SANITIZE)
  # C99 inline functions with no definition elsewhere: -O2 inlines them all, an instrumented -O2 not quite
  list(APPEND KHR_GAME_FLAGS "$<$<COMPILE_LANGUAGE:C>:-Dinline=__inline__ __attribute__((always_inline))>")
endif()
if(KHR_SANITIZE AND KHR_SAN_LIBDIR)
  list(APPEND KHR_SAN_LINK -L${KHR_SAN_LIBDIR} -Wl,-rpath,${KHR_SAN_LIBDIR})
endif()
if(KHR_AUTO_INIT)
  list(APPEND KHR_GAME_FLAGS -ftrivial-auto-var-init=${KHR_AUTO_INIT})
  list(APPEND KHR_SAN_PORT_FLAGS -ftrivial-auto-var-init=${KHR_AUTO_INIT})
endif()
if(KHR_CALLTRACE)
  # with a dump of every unit's calls beside its object, for tools/sansweep.py calls
  list(APPEND KHR_GAME_FLAGS -finstrument-functions -fdump-tree-gimple-lineno)
endif()
set(CMAKE_C_STANDARD 99)
set(CMAKE_C_EXTENSIONS ON)

add_library(game OBJECT ${KHR_GAME_SOURCES})
if(KHR_SANITIZE)
  foreach(src ${KHR_GAME_SOURCES})
    if(src MATCHES "/LoadStageModels_0209ab64\\.c$") # an inline function that calls itself
      set_property(SOURCE ${src} APPEND PROPERTY COMPILE_OPTIONS -Uinline)
    endif()
  endforeach()
endif()
if("address" IN_LIST khr_san_list)
  # the expanded heap's own routines work on the block headers khr_sanheap.c keeps poisoned
  foreach(src ${KHR_GAME_SOURCES})
    if(src MATCHES "/arm9/(library_nitro_nns/func_02012(bd0|bfc|c24|c80|cf8|e9c|f50|b3c)|library_nitro_nns/func_02013(000|164)|library_nns_fnd/func_020132c4|unclassified_helpers/func_02012c54|memory/findLargestAlignedHeapBlock_02013304)\\.c$")
      set_property(SOURCE ${src} APPEND PROPERTY COMPILE_OPTIONS -fno-sanitize=address)
    endif()
  endforeach()
endif()
target_compile_options(game PRIVATE ${KHR_GAME_FLAGS})
# The five ov022 movie units are C++ (classes over the game's own reader vtable).
# They use no library: no exceptions, no RTTI, nothing from libstdc++ is linked.
# Fedora's i686 libstdc++ keeps bits/c++config.h in a target directory g++ -m32
# does not search by itself.
if(KHR_ARM)
  set(KHR_CXX_FLAGS -fno-exceptions -fno-rtti -fno-threadsafe-statics)
else()
  string(REGEX MATCH "^[0-9]+" khr_gxx_major "${CMAKE_CXX_COMPILER_VERSION}")
  set(KHR_CXX_TARGET_INCLUDE /usr/include/c++/${khr_gxx_major}/i686-redhat-linux
      CACHE PATH "i686 libstdc++ target headers")
  set(KHR_CXX_FLAGS -fno-exceptions -fno-rtti -fno-threadsafe-statics -isystem ${KHR_CXX_TARGET_INCLUDE})
endif()
target_compile_options(game PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${KHR_CXX_FLAGS}>)
# the redirected header copies come before the decomp's own (docs/port/memory.md)
target_include_directories(game PRIVATE ${KHR_REDIRECT}/include ${KHR_DECOMP}/include
  ${KHR_ROOT}/port/include)

# The port's own code linked with the game: the HAL (C for the original-assembly
# SDK routines, named for the routines they replace) and the runtime.
set(KHR_PORT_SOURCES
  port/gfx/g3d_geometry.c
  port/gfx/g3d_queue.c
  port/gfx/g3d_interp.c
  port/gfx/g3d_bench.c
  port/gpu/gpu2d.c
  port/gpu/parts.c
  port/gpu/gpu3d.c
  port/gpu/texdecode.c
  port/gpu/vram_map.c
  port/hal/bios.c
  port/hal/g2d_canvas.c
  port/hal/gx_mtx.c
  port/hal/math_qsort.c
  port/hal/math_sha1.c
  port/hal/menu_state.c
  port/hal/mi_copy.c
  port/hal/msl_rt.c
  port/hal/os_context.c
  port/hal/os_cpu.c
  port/hal/os_irq.c
  port/mods/khr_mods.c
  port/mods/khr_mods_rom.c
  port/mods/khr_mods_sheet.c
  port/mods/khr_mods_sound.c
  port/mods/khr_mods_tex.c
  port/mods/khr_mods_texmake.c
  port/mods/khr_mods_text.c
  port/movie/khr_movie.c
  port/movie/mobiclip_frame_core.cpp
  port/movie/mobiclip_reference.cpp
  port/render/khr_display.c
  port/render/khr_script.c
  port/render/khr_gl2d.c
  port/render/khr_glcache.c
  port/render/khr_gl3d.c port/render/khr_hud.c port/render/khr_hudsize.c
  port/render/khr_gl_present.c
  port/render/khr_layout.c
  port/render/khr_menu.c
  port/render/khr_shortcuts.c
  port/render/khr_icons.c
  port/render/khr_photo.c
  port/render/khr_power.c
  port/render/khr_battery.c
  port/render/khr_gx.c
  port/render/khr_render3d.c
  port/sound/channels.c
  port/sound/snd7_alarm.c
  port/sound/snd7_bank.c
  port/sound/snd7_channel.c
  port/sound/snd7_command.c
  port/sound/snd7_driver.c
  port/sound/snd7_hw.c
  port/sound/snd7_os.c
  port/sound/snd7_seq.c
  port/sound/snd7_tables.c
  port/runtime/khr_alarm.c
  port/runtime/khr_arena.c
  port/runtime/khr_backup.c
  port/runtime/khr_saves.c
  port/runtime/khr_card.c
  port/runtime/khr_cheat.c
  port/runtime/khr_codetables.c
  port/runtime/khr_dma.c
  port/runtime/khr_dsprot.c
  port/runtime/khr_fileid.c
  port/runtime/khr_goto.c
  port/runtime/khr_trace.c
  port/runtime/khr_gxdump.c
  port/runtime/khr_hw.c
  port/runtime/khr_irq.c
  port/runtime/khr_movie_watch.c
  port/runtime/khr_overlay.c
  port/runtime/khr_prof.c
  port/runtime/khr_pxi.c
  port/runtime/khr_rtc.c
  port/runtime/khr_wm.c
  port/runtime/khr_note.c
  port/runtime/khr_air.c
  port/runtime/khr_online.c
  port/runtime/khr_post.c
  port/runtime/khr_sha256.c
  port/third_party/monocypher.c
  port/runtime/khr_live.c
  port/runtime/khr_reset.c
  port/runtime/khr_romfill.c
  port/runtime/khr_settings.c
  port/runtime/khr_shared.c
  port/runtime/khr_sound.c
  port/runtime/khr_synctrace.c
  port/runtime/khr_threads.c
  port/runtime/khr_tick.c
  port/runtime/khr_vram.c)
if(VITA)
  list(APPEND KHR_PORT_SOURCES
    port/host/vita/net.c
    port/host/arm/context_arm.c
    port/host/arm/context_switch.S)
elseif(KHR_ARM_LINUX)
  # the Vita's context switch and stack pool, Linux's offscreen GL and write watch
  list(APPEND KHR_PORT_SOURCES
    port/host/arm/context_arm.c
    port/host/arm/context_switch.S
    port/host/arm/linux_arm.c
    port/host/linux/coverage.c
    port/host/linux/sample.c
    port/host/linux/div_fixup.c
    port/host/linux/gl_offscreen.c
    port/host/linux/net.c
    port/host/linux/watch.c)
else()
  list(APPEND KHR_PORT_SOURCES
    port/host/linux/context_ucontext.c
    port/host/linux/coverage.c
    port/host/linux/sample.c
    port/host/linux/div_fixup.c
    port/host/linux/gl_offscreen.c
    port/host/linux/net.c
    port/host/linux/watch.c)
endif()
if(KHR_CALLTRACE)
  list(APPEND KHR_PORT_SOURCES port/runtime/khr_calltrace.c)
endif()
if("address" IN_LIST khr_san_list)
  list(APPEND KHR_PORT_SOURCES port/runtime/khr_sanheap.c)
endif()
add_library(port OBJECT ${KHR_PORT_SOURCES})
target_compile_options(port PRIVATE ${KHR_ARCH_FLAGS} ${KHR_NOPIE} -fno-strict-aliasing -O1 -g ${KHR_SAN_PORT_FLAGS}
  $<$<COMPILE_LANGUAGE:C>:-Wall> $<$<COMPILE_LANGUAGE:CXX>:-Wall ${KHR_CXX_FLAGS}>)
if(VITA)
  # newlib has no execinfo.h or dlfcn.h; bit 31 is set in every host address
  target_include_directories(port BEFORE PRIVATE port/host/vita/compat)
  target_compile_definitions(port PRIVATE KHR_HOST_HIGH_POINTERS=1)
elseif(KHR_ARM_LINUX AND KHR_ARM_HIGH)
  # linked at 0x81000000 with its stacks above 0x80000000, as on the Vita (host/arm/linux_arm.c)
  target_compile_definitions(port PRIVATE KHR_HOST_HIGH_POINTERS=1 KHR_ARM_HIGH=1)
endif()
# the 2D engines, the 3D and the movie decoder run every frame
set_source_files_properties(port/gpu/gpu2d.c port/gpu/vram_map.c port/gfx/g3d_geometry.c port/gfx/g3d_queue.c port/gfx/g3d_interp.c port/gpu/gpu3d.c
  port/gpu/texdecode.c port/render/khr_gl3d.c port/render/khr_hud.c port/render/khr_hudsize.c port/render/khr_gx.c port/render/khr_gl2d.c port/render/khr_layout.c
  port/movie/mobiclip_frame_core.cpp port/movie/mobiclip_reference.cpp
  port/mods/khr_mods_sheet.c port/mods/khr_mods_sound.c port/mods/khr_mods_tex.c port/mods/khr_mods_texmake.c
  port/sound/channels.c port/sound/snd7_channel.c port/sound/snd7_seq.c port/runtime/khr_sound.c port/runtime/khr_sha256.c port/third_party/monocypher.c
  port/runtime/khr_hw.c port/runtime/khr_vram.c port/hal/mi_copy.c port/hal/gx_mtx.c port/hal/os_cpu.c port/hal/os_irq.c
  PROPERTIES COMPILE_OPTIONS -O2)
target_include_directories(port PRIVATE port/include port/runtime port/hal)
if(NOT VITA)
  target_link_libraries(port PRIVATE PkgConfig::SDL2 ${KHR_GLES2_LIB} ${KHR_EGL_LIB})
endif()
file(GENERATE OUTPUT ${KHR_LINK}/port_objects.txt CONTENT "$<JOIN:$<TARGET_OBJECTS:port>,\n>\n")

# Symbol resolution over the compiled objects: stubs, aliases, renamed copies.
file(GENERATE OUTPUT ${KHR_LINK}/game_objects.txt CONTENT "$<JOIN:$<TARGET_OBJECTS:game>,\n>\n")
# The host libraries whose names the game must not take (link.py renames such definitions)
if(VITA)
  set(khr_vita_lib $ENV{VITASDK}/arm-vita-eabi/lib)
  # libgcc: the EABI helpers GCC calls (__aeabi_idiv, __aeabi_ldivmod, ...)
  execute_process(COMMAND ${CMAKE_C_COMPILER} -print-libgcc-file-name
                  OUTPUT_VARIABLE KHR_LIBGCC OUTPUT_STRIP_TRAILING_WHITESPACE)
  set(KHR_HOST_LIBS --host-lib ${khr_vita_lib}/libc.a --host-lib ${khr_vita_lib}/libm.a
      --host-lib ${khr_vita_lib}/libvitaGL.a --host-lib ${khr_vita_lib}/libmathneon.a
      --host-lib ${khr_vita_lib}/libvitashark.a --host-lib ${KHR_LIBGCC})
else()
  if(KHR_ARM_LINUX)
    set(khr_m32)
  else()
    set(khr_m32 -m32)
  endif()
  execute_process(COMMAND ${CMAKE_C_COMPILER} ${khr_m32} -print-file-name=libc.so.6
                  OUTPUT_VARIABLE KHR_LIBC OUTPUT_STRIP_TRAILING_WHITESPACE)
  execute_process(COMMAND ${CMAKE_C_COMPILER} ${khr_m32} -print-file-name=libm.so.6
                  OUTPUT_VARIABLE KHR_LIBM OUTPUT_STRIP_TRAILING_WHITESPACE)
  find_library(KHR_SDL2_LIB NAMES SDL2-2.0 SDL2 PATHS ${KHR_LINUX_LIBDIR} NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
  get_filename_component(KHR_SDL2_REAL ${KHR_SDL2_LIB} REALPATH)
  set(KHR_HOST_LIBS --host-lib ${KHR_LIBC} --host-lib ${KHR_LIBM} --host-lib ${KHR_SDL2_REAL})
  foreach(san asan ubsan) # their entry points are the host's
    if((san STREQUAL asan AND "address" IN_LIST khr_san_list) OR (san STREQUAL ubsan AND "undefined" IN_LIST khr_san_list))
      find_library(KHR_LIB_${san} NAMES lib${san}.so lib${san}.so.8 lib${san}.so.1
                   PATHS ${KHR_SAN_LIBDIR} ${KHR_LINUX_LIBDIR} NO_DEFAULT_PATH REQUIRED)
      get_filename_component(khr_san_real ${KHR_LIB_${san}} REALPATH)
      list(APPEND KHR_HOST_LIBS --host-lib ${khr_san_real})
    endif()
  endforeach()
  if(KHR_ARM_LINUX)
    execute_process(COMMAND ${CMAKE_C_COMPILER} -print-libgcc-file-name
                    OUTPUT_VARIABLE KHR_LIBGCC OUTPUT_STRIP_TRAILING_WHITESPACE)
    list(APPEND KHR_HOST_LIBS --host-lib ${KHR_LIBGCC})
  endif()
endif()
add_custom_command(
  OUTPUT ${KHR_LINK}/stubs.c ${KHR_LINK}/aliases.ld ${KHR_LINK}/objects.rsp
         ${KHR_LINK}/link_report.json ${KHR_LINK}/link.stamp
  COMMAND ${Python3_EXECUTABLE} -m tools.gen link --decomp ${KHR_DECOMP}
          --objects ${KHR_LINK}/game_objects.txt --out ${KHR_LINK}
          ${KHR_HOST_LIBS}
          --objcopy ${CMAKE_OBJCOPY} --port-objects ${KHR_LINK}/port_objects.txt
  DEPENDS game $<TARGET_OBJECTS:game> ${KHR_LINK}/game_objects.txt
          port $<TARGET_OBJECTS:port> ${KHR_LINK}/port_objects.txt
          ${KHR_ROOT}/tools/gen/link.py ${KHR_ROOT}/tools/gen/elf32.py
  WORKING_DIRECTORY ${KHR_ROOT}
  COMMENT "Resolving game symbols"
  VERBATIM)

if(VITA)
  add_executable(khrevita
    port/host/vita/main.c
    port/host/vita/video.c
    port/host/vita/shacccg_ext.c
    port/render/khr_glslpp.c
    port/host/vita/stub_vita.c
    port/host/arm/div_ds.c
    port/host/arm/ldiv_ds.S
    $<TARGET_OBJECTS:port>
    ${KHR_LINK}/stubs.c)
  target_compile_options(khrevita PRIVATE -O1 -g -Wall)
  target_include_directories(khrevita PRIVATE port/runtime port/include)
  # mwcc's division by zero (host/arm/div_ds.c); the game's objects and the port's mix enum sizes
  # with the Vita's libraries only where no enum crosses
  target_link_options(khrevita PRIVATE "@${KHR_LINK}/objects.rsp" "${KHR_LINK}/aliases.ld"
    -Wl,--wrap=__aeabi_idiv -Wl,--wrap=__aeabi_uidiv -Wl,--wrap=__aeabi_idivmod -Wl,--wrap=__aeabi_uidivmod
    -Wl,--wrap=__aeabi_ldivmod -Wl,--wrap=__aeabi_uldivmod
    -Wl,--no-enum-size-warning
    # room after the text segment for the SCE module data vita-elf-create appends
    -Wl,--defsym=__sce_headroom=0x10000)
  option(KHR_STALLS "time card accesses, uploads, waits and frames (checking build, host/vita/stalls.c)" OFF)
  if(KHR_STALLS)
    target_sources(khrevita PRIVATE port/host/vita/stalls.c)
    foreach(name func_02009c4c sceIoRead sceIoPread sceIoWrite sceIoOpen sceIoClose sceIoLseek malloc free glCompileShader
        glLinkProgram glProgramBinary glTexImage2D glTexSubImage2D khr_host_sem_wait khr_host_present_gl khr_power_worked khr_irq_wait khr_irq_poll khr_thread_switch OS_SleepThread_02002aa8
        func_02009e80 sceKernelDelayThread khr_gx_flush)
      target_link_options(khrevita PRIVATE -Wl,--wrap=${name})
    endforeach()
  endif()
  target_link_options(khrevita PRIVATE -Wl,--wrap=shark_compile_shader_extended) # port/host/vita/shacccg_ext.c
  target_link_libraries(khrevita PRIVATE vitaGL vitashark mathneon SceShaccCg_stub
    SceKernelDmacMgr_stub SceGxm_stub SceDisplay_stub SceCtrl_stub SceTouch_stub SceAppMgr_stub SceAppUtil_stub
    SceCommonDialog_stub SceSysmodule_stub SceIme_stub ScePower_stub SceRegistryMgr_stub SceRtc_stub SceKernelThreadMgr_stub SceAudio_stub SceNet_stub SceNetCtl_stub m c)
  set(KHR_VITA_TITLEID KHRV00001 CACHE STRING "Vita title id")
  set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")
  vita_create_self(eboot.bin khrevita UNSAFE)
  # The shaders as the console compiled them (tools/vita_shaders.py make; not in the repository): without them the first start compiles them.
  file(GLOB khr_shader_files ${KHR_ROOT}/port/host/vita/shaders/*.bin)
  if(khr_shader_files)
    set(khr_shaders FILE ${KHR_ROOT}/port/host/vita/shaders shaders)
  endif()
  vita_create_vpk(khrevita.vpk ${KHR_VITA_TITLEID} eboot.bin
    VERSION 01.32
    NAME "khReVita"
    FILE ${KHR_ROOT}/port/host/vita/sce_sys/icon0.png sce_sys/icon0.png
    FILE ${KHR_ROOT}/port/host/vita/sce_sys/livearea sce_sys/livearea
    FILE ${KHR_ROOT}/layouts layouts
    FILE ${KHR_ROOT}/licenses licenses
    FILE ${KHR_ROOT}/THIRD_PARTY.md licenses/THIRD_PARTY.md
    ${khr_shaders})
else()
add_executable(khrevita
  port/host/sdl2/main.c
  port/host/sdl2/video.c
  port/runtime/stub_support.c
  $<$<BOOL:${KHR_ARM_LINUX}>:port/host/arm/div_ds.c>
  $<$<BOOL:${KHR_ARM_LINUX}>:port/host/arm/ldiv_ds.S>
  $<TARGET_OBJECTS:port>
  ${KHR_LINK}/stubs.c)
target_compile_options(khrevita PRIVATE ${KHR_ARCH_FLAGS} -fno-pie -O1 -g -Wall ${KHR_SAN_PORT_FLAGS})
target_include_directories(khrevita PRIVATE port/runtime port/include)
target_link_options(khrevita PRIVATE ${KHR_ARCH_FLAGS} -no-pie -rdynamic ${KHR_SAN_LINK}
  "@${KHR_LINK}/objects.rsp" "${KHR_LINK}/aliases.ld")
if(KHR_ARM_LINUX)
  # the Vita's division wraps (host/arm/div_ds.c) and its image address
  target_link_options(khrevita PRIVATE
    -Wl,--wrap=__aeabi_idiv -Wl,--wrap=__aeabi_uidiv -Wl,--wrap=__aeabi_idivmod -Wl,--wrap=__aeabi_uidivmod
    -Wl,--wrap=__aeabi_ldivmod -Wl,--wrap=__aeabi_uldivmod)
  if(KHR_ARM_HIGH)
    target_link_options(khrevita PRIVATE -Wl,-Ttext-segment=0x81000000)
  else()
    # above the DS's addresses, near where i386 links (armhf's default, 0x10000, puts the bss over them)
    target_link_options(khrevita PRIVATE -Wl,-Ttext-segment=0x08100000)
  endif()
endif()
target_link_libraries(khrevita PRIVATE PkgConfig::SDL2 ${KHR_GLES2_LIB} ${KHR_EGL_LIB} m)
endif()
set_property(TARGET khrevita APPEND PROPERTY LINK_DEPENDS
  ${KHR_LINK}/objects.rsp ${KHR_LINK}/aliases.ld ${KHR_LINK}/link.stamp)

if(VITA)
  return()
endif()

if(KHR_ARM_LINUX)
  # the Vita's context switch and stack checks, under qemu (tools/arm.sh test)
  add_executable(context_arm_test port/tests/context_arm_test.c port/host/arm/context_arm.c
    port/host/arm/context_switch.S)
  target_compile_options(context_arm_test PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall)
  target_include_directories(context_arm_test PRIVATE port/runtime)
  target_link_options(context_arm_test PRIVATE ${KHR_ARCH_FLAGS})
endif()

# The 3D pipeline's tests (port/tests/g3d_test.c): hand-written command streams through the geometry
# engine and the GX hook, drawn by the reference rasteriser and the GL ES 2 renderer.
enable_testing()
add_executable(g3d_test
  port/tests/g3d_test.c
  port/render/khr_photo.c
  port/tests/mods_none.c
  port/gfx/g3d_geometry.c
  port/gfx/g3d_interp.c
  port/gfx/g3d_queue.c
  port/gpu/gpu3d.c
  port/gpu/texdecode.c
  port/render/khr_gl3d.c port/render/khr_hud.c port/render/khr_hudsize.c
  port/render/khr_glcache.c
  port/render/khr_gx.c
  port/runtime/khr_hw.c
  port/runtime/khr_prof.c
  port/runtime/khr_vram.c
  port/gpu/vram_map.c
  port/host/linux/gl_offscreen.c)
target_compile_options(g3d_test PRIVATE ${KHR_ARCH_FLAGS} -fno-pie -O1 -g -Wall)
target_include_directories(g3d_test PRIVATE port/include port/runtime)
target_link_options(g3d_test PRIVATE ${KHR_ARCH_FLAGS} -no-pie)
if(KHR_ARM_LINUX)
  target_link_options(g3d_test PRIVATE -Wl,-Ttext-segment=0x08100000) # armhf's default image is over DS addresses
endif()
target_link_libraries(g3d_test PRIVATE ${KHR_GLES2_LIB} ${KHR_EGL_LIB} m pthread)
add_test(NAME g3d_test COMMAND g3d_test)

# The sprites on the GPU against the software engine, also with the Vita's coarse interpolation (port/tests/sprite_test.c).
add_executable(sprite_test
  port/tests/sprite_test.c
  port/gpu/gpu2d.c
  port/gpu/parts.c
  port/render/khr_gl2d.c
  port/render/khr_glcache.c
  port/render/khr_hud.c port/render/khr_hudsize.c
  port/runtime/khr_hw.c
  port/runtime/khr_prof.c
  port/runtime/khr_vram.c
  port/gpu/vram_map.c
  port/host/linux/gl_offscreen.c)
target_compile_options(sprite_test PRIVATE ${KHR_ARCH_FLAGS} -fno-pie -O1 -g -Wall)
target_include_directories(sprite_test PRIVATE port/include port/runtime)
target_link_options(sprite_test PRIVATE ${KHR_ARCH_FLAGS} -no-pie)
if(KHR_ARM_LINUX)
  target_link_options(sprite_test PRIVATE -Wl,-Ttext-segment=0x08100000)
endif()
target_link_libraries(sprite_test PRIVATE ${KHR_GLES2_LIB} ${KHR_EGL_LIB} m)
add_test(NAME sprite_test COMMAND sprite_test)

# Dumped frames drawn again by either renderer, without the game (port/tests/draw_replay.c, tools/oracle.py redraw).
add_executable(draw_replay
  port/tests/draw_replay.c
  port/tests/mods_none.c
  port/tests/threads_none.c
  port/gfx/g3d_geometry.c
  port/gfx/g3d_interp.c
  port/gfx/g3d_queue.c
  port/gpu/gpu2d.c
  port/gpu/parts.c
  port/gpu/gpu3d.c
  port/gpu/texdecode.c
  port/render/khr_gl3d.c port/render/khr_hud.c port/render/khr_hudsize.c
  port/render/khr_glcache.c
  port/render/khr_gx.c
  port/runtime/khr_hw.c
  port/runtime/khr_prof.c
  port/runtime/khr_vram.c
  port/gpu/vram_map.c
  port/host/linux/gl_offscreen.c)
target_compile_options(draw_replay PRIVATE ${KHR_ARCH_FLAGS} -fno-pie -O2 -g -Wall)
target_include_directories(draw_replay PRIVATE port/include port/runtime)
target_link_options(draw_replay PRIVATE ${KHR_ARCH_FLAGS} -no-pie)
if(KHR_ARM_LINUX)
  target_link_options(draw_replay PRIVATE -Wl,-Ttext-segment=0x08100000)
endif()
target_link_libraries(draw_replay PRIVATE ${KHR_GLES2_LIB} ${KHR_EGL_LIB} m)

# What a pack of large textures costs the GPU's memory in a dumped frame, by a model (port/tests/texfetch.c).
add_executable(texfetch port/tests/texfetch.c port/mods/khr_mods_texmake.c port/gfx/g3d_geometry.c port/gfx/g3d_queue.c port/gpu/texdecode.c
  port/tests/threads_none.c port/runtime/khr_prof.c)
target_compile_options(texfetch PRIVATE ${KHR_ARCH_FLAGS} -O2 -g -Wall)
target_include_directories(texfetch PRIVATE port/include port/runtime)
target_link_options(texfetch PRIVATE ${KHR_ARCH_FLAGS})
target_link_libraries(texfetch PRIVATE m)

# Recorded command streams (KHR_G3D_RECORD) replayed: NEON against plain C, bit for bit, and timed
# (port/tests/g3d_replay.c; tools/arm.sh test runs it on build/g3d/*.g3d under qemu).
add_executable(g3d_replay port/tests/g3d_replay.c port/gfx/g3d_geometry.c port/gfx/g3d_interp.c port/gfx/g3d_bench.c)
target_compile_options(g3d_replay PRIVATE ${KHR_ARCH_FLAGS} -O2 -g -Wall)
target_link_options(g3d_replay PRIVATE ${KHR_ARCH_FLAGS})
target_link_libraries(g3d_replay PRIVATE m)

# How far off the pictures between two lists are, on the same recordings (port/tests/interp_error.c; docs/port/render.md).
add_executable(interp_error port/tests/interp_error.c port/gfx/g3d_geometry.c port/gfx/g3d_interp.c port/gfx/g3d_bench.c)
target_compile_options(interp_error PRIVATE ${KHR_ARCH_FLAGS} -O2 -g -Wall)
target_link_options(interp_error PRIVATE ${KHR_ARCH_FLAGS})
target_link_libraries(interp_error PRIVATE m)

# The sound channels' integer rendering against the float one (port/tests/sound_test.c; ARM).
add_executable(sound_test port/tests/sound_test.c port/sound/channels.c)
target_compile_options(sound_test PRIVATE ${KHR_ARCH_FLAGS} -O2 -g -Wall)
target_link_options(sound_test PRIVATE ${KHR_ARCH_FLAGS})
target_link_libraries(sound_test PRIVATE m)

# The input script parser's tests (port/tests/script_test.c): steps, more than 512 of them, includes.
add_executable(script_test port/tests/script_test.c port/render/khr_script.c)
target_compile_options(script_test PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall)
target_include_directories(script_test PRIVATE port/include port/runtime)
target_link_options(script_test PRIVATE ${KHR_ARCH_FLAGS})
add_test(NAME script_test COMMAND script_test ${CMAKE_CURRENT_BINARY_DIR})

# The clock and the sound's alarms (port/tests/clock_test.c): the menu, long loads, the console asleep, days of play.
add_executable(clock_test port/tests/clock_test.c port/runtime/khr_pxi.c)
target_compile_options(clock_test PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall)
target_include_directories(clock_test PRIVATE port/include port/runtime)
target_link_options(clock_test PRIVATE ${KHR_ARCH_FLAGS})
add_test(NAME clock_test COMMAND clock_test)

# The right stick's shortcuts (port/tests/shortcuts_test.c).
add_executable(shortcuts_test port/tests/shortcuts_test.c port/render/khr_shortcuts.c)
target_compile_options(shortcuts_test PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall)
target_include_directories(shortcuts_test PRIVATE port/include port/runtime)
target_link_options(shortcuts_test PRIVATE ${KHR_ARCH_FLAGS})
target_link_libraries(shortcuts_test PRIVATE m)
add_test(NAME shortcuts_test COMMAND shortcuts_test)
# The Vita's buttons in the game's texts and pictures (port/tests/icons_test.c includes them).
add_executable(icons_test port/tests/icons_test.c)
target_compile_options(icons_test PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall)
target_include_directories(icons_test PRIVATE port/include port/runtime)
target_link_options(icons_test PRIVATE ${KHR_ARCH_FLAGS})
target_link_libraries(icons_test PRIVATE m)
add_test(NAME icons_test COMMAND icons_test)
# The settings menu's pages (port/tests/menu_test.c includes render/khr_menu.c).
add_executable(menu_test port/tests/menu_test.c port/render/khr_shortcuts.c)
target_compile_options(menu_test PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall)
target_include_directories(menu_test PRIVATE port/include port/runtime)
target_link_options(menu_test PRIVATE ${KHR_ARCH_FLAGS})
target_link_libraries(menu_test PRIVATE ${KHR_GLES2_LIB} m)
add_test(NAME menu_test COMMAND menu_test)
# The HUD at the edges (port/tests/hud_test.c).
add_executable(hud_test port/tests/hud_test.c port/render/khr_hud.c port/render/khr_hudsize.c)
target_compile_options(hud_test PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall)
target_link_options(hud_test PRIVATE ${KHR_ARCH_FLAGS})
add_test(NAME hud_test COMMAND hud_test)

# The one-screen layouts (port/tests/layout_test.c), with the shipped files.
add_executable(layout_test port/tests/layout_test.c port/render/khr_layout.c port/render/khr_hudsize.c)
target_compile_options(layout_test PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall)
target_include_directories(layout_test PRIVATE port/include port/runtime)
target_link_options(layout_test PRIVATE ${KHR_ARCH_FLAGS})
target_link_libraries(layout_test PRIVATE ${KHR_GLES2_LIB})
add_test(NAME layout_test COMMAND layout_test WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME layout_test_side COMMAND layout_test side WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME layout_test_big COMMAND layout_test big WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# Tag Mode over the local network (port/tests/air_test.c): two and more copies on a made-up network, losses, hostile packets.
add_executable(air_test port/tests/air_test.c port/runtime/khr_air.c)
target_compile_options(air_test PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall)
target_include_directories(air_test PRIVATE port/include port/runtime)
target_link_options(air_test PRIVATE ${KHR_ARCH_FLAGS})
add_test(NAME air_test COMMAND air_test)

# Tag Mode's server from the player's side (port/tests/post_test.c): the ciphers' published examples, a made-up server and network, hostile packets.
add_executable(post_test port/tests/post_test.c port/runtime/khr_post.c port/runtime/khr_air.c port/runtime/khr_sha256.c port/third_party/monocypher.c)
target_compile_options(post_test PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall)
target_include_directories(post_test PRIVATE port/include port/runtime)
target_link_options(post_test PRIVATE ${KHR_ARCH_FLAGS})
add_test(NAME post_test COMMAND post_test)
# Its settings: the servers' keys that are remembered, no random numbers (port/tests/online_test.c).
add_executable(online_test port/tests/online_test.c port/runtime/khr_post.c port/runtime/khr_air.c port/runtime/khr_settings.c port/runtime/khr_sha256.c port/third_party/monocypher.c)
target_compile_options(online_test PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall)
target_include_directories(online_test PRIVATE port/include port/runtime)
target_link_options(online_test PRIVATE ${KHR_ARCH_FLAGS})
add_test(NAME online_test COMMAND online_test)
# A friend's new note: which letter of the save gets it, and nothing else written (port/tests/note_test.c).
add_executable(note_test port/tests/note_test.c port/runtime/khr_note.c)
target_compile_options(note_test PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall)
target_include_directories(note_test PRIVATE port/include port/runtime)
target_link_options(note_test PRIVATE ${KHR_ARCH_FLAGS})
add_test(NAME note_test COMMAND note_test)
# Players for the real server, over the real network code (port/tests/post_peer.c; tools/tagservertest.py starts it).
add_executable(post_peer port/tests/post_peer.c port/runtime/khr_post.c port/runtime/khr_air.c port/runtime/khr_sha256.c port/third_party/monocypher.c port/host/linux/net.c)
target_compile_options(post_peer PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall)
target_include_directories(post_peer PRIVATE port/include port/runtime)
target_link_options(post_peer PRIVATE ${KHR_ARCH_FLAGS})

# The save's backups (port/tests/saves_test.c), in a folder of its own.
add_executable(saves_test port/tests/saves_test.c port/runtime/khr_saves.c)
target_compile_options(saves_test PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall)
target_include_directories(saves_test PRIVATE port/include port/runtime)
target_link_options(saves_test PRIVATE ${KHR_ARCH_FLAGS})
add_test(NAME saves_test COMMAND saves_test ${CMAKE_CURRENT_BINARY_DIR})

# The battery test's steps and sums (port/tests/battery_test.c), on a made-up battery.
add_executable(battery_test port/tests/battery_test.c)
target_compile_options(battery_test PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall)
target_include_directories(battery_test PRIVATE port/include port/runtime)
target_link_options(battery_test PRIVATE ${KHR_ARCH_FLAGS})
add_test(NAME battery_test COMMAND battery_test ${CMAKE_CURRENT_BINARY_DIR})

# The mods' tests (port/tests/mods_test.c): a made-up card and mods, good and bad.
add_executable(mods_test port/tests/mods_test.c port/gpu/texdecode.c port/mods/khr_mods.c port/mods/khr_mods_rom.c
  port/mods/khr_mods_sheet.c port/mods/khr_mods_sound.c port/mods/khr_mods_tex.c port/mods/khr_mods_texmake.c port/mods/khr_mods_text.c)
target_compile_options(mods_test PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall ${KHR_MODS_TEST_FLAGS})
target_include_directories(mods_test PRIVATE port/include port/runtime)
target_link_options(mods_test PRIVATE ${KHR_ARCH_FLAGS} ${KHR_MODS_TEST_FLAGS})
target_link_libraries(mods_test PRIVATE m pthread)
add_test(NAME mods_test COMMAND mods_test ${CMAKE_CURRENT_BINARY_DIR})

# The mods' 3D textures from the file to the GPU (port/tests/modtex_test.c): the decoder's thread and the renderer, short of room.
add_executable(modtex_test port/tests/modtex_test.c port/gpu/texdecode.c port/mods/khr_mods.c port/mods/khr_mods_rom.c
  port/mods/khr_mods_sheet.c port/mods/khr_mods_sound.c port/mods/khr_mods_tex.c port/mods/khr_mods_texmake.c port/mods/khr_mods_text.c
  port/gfx/g3d_geometry.c port/gfx/g3d_interp.c port/gfx/g3d_queue.c port/gpu/gpu3d.c port/render/khr_gl3d.c port/render/khr_hud.c port/render/khr_hudsize.c
  port/render/khr_glcache.c port/render/khr_gx.c port/runtime/khr_hw.c port/runtime/khr_prof.c port/runtime/khr_vram.c
  port/gpu/vram_map.c port/host/linux/gl_offscreen.c)
target_compile_options(modtex_test PRIVATE ${KHR_ARCH_FLAGS} -fno-pie -O1 -g -Wall)
target_include_directories(modtex_test PRIVATE port/include port/runtime)
target_link_options(modtex_test PRIVATE ${KHR_ARCH_FLAGS} -no-pie)
if(KHR_ARM_LINUX)
  target_link_options(modtex_test PRIVATE -Wl,-Ttext-segment=0x08100000) # as g3d_test
endif()
target_link_libraries(modtex_test PRIVATE ${KHR_GLES2_LIB} ${KHR_EGL_LIB} m pthread)
add_test(NAME modtex_test COMMAND modtex_test ${CMAKE_CURRENT_BINARY_DIR})

# The SDK quicksort's tests (port/tests/qsort_test.c).
add_executable(qsort_test port/tests/qsort_test.c port/hal/math_qsort.c)
target_compile_options(qsort_test PRIVATE ${KHR_ARCH_FLAGS} -O1 -g -Wall)
target_include_directories(qsort_test PRIVATE port/include port/hal)
target_link_options(qsort_test PRIVATE ${KHR_ARCH_FLAGS})
add_test(NAME qsort_test COMMAND qsort_test)

# Whole textures decoded as texel by texel (port/tests/tex_test.c).
add_executable(tex_test port/tests/tex_test.c port/gpu/texdecode.c)
target_compile_options(tex_test PRIVATE ${KHR_ARCH_FLAGS} -O2 -g -Wall)
target_link_options(tex_test PRIVATE ${KHR_ARCH_FLAGS})
add_test(NAME tex_test COMMAND tex_test)

add_executable(glslpp_test port/tests/glslpp_test.c port/render/khr_glslpp.c)
add_test(NAME glslpp_test COMMAND glslpp_test)
