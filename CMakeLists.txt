# Native 32-bit Linux build of the game's C (see docs/port/link.md).
#   tools/container.sh run cmake -S . -B build/linux -G Ninja
#   tools/container.sh run ninja -C build/linux
cmake_minimum_required(VERSION 3.20)
project(khrevita C CXX)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(PkgConfig REQUIRED)
set(ENV{PKG_CONFIG_PATH} "/usr/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}")
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
# GL ES 2 for the 3D and the window (the Vita's vitaGL offers the same API); EGL for an offscreen context
# (the 32-bit libraries in /usr/lib: CMake would otherwise look in lib64 first)
set_property(GLOBAL PROPERTY FIND_LIBRARY_USE_LIB64_PATHS FALSE)
find_library(KHR_GLES2_LIB NAMES GLESv2 PATHS /usr/lib NO_DEFAULT_PATH REQUIRED)
find_library(KHR_EGL_LIB NAMES EGL PATHS /usr/lib NO_DEFAULT_PATH REQUIRED)

set(KHR_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
set(KHR_DECOMP ${KHR_ROOT}/external/kh-recoded-decomp CACHE PATH "decomp checkout")
set(KHR_GEN ${CMAKE_BINARY_DIR}/gen)
set(KHR_PATCHED ${CMAKE_BINARY_DIR}/patched)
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
set(KHR_ARCH_FLAGS -m32)
set(KHR_GAME_FLAGS ${KHR_ARCH_FLAGS} -fsigned-char -fno-strict-aliasing -fwrapv -fno-aggressive-loop-optimizations -fcommon
    -fno-pie -O2 -g -w)
set(CMAKE_C_STANDARD 99)
set(CMAKE_C_EXTENSIONS ON)

add_library(game OBJECT ${KHR_GAME_SOURCES})
target_compile_options(game PRIVATE ${KHR_GAME_FLAGS})
# The five ov022 movie units are C++ (classes over the game's own reader vtable).
# They use no library: no exceptions, no RTTI, nothing from libstdc++ is linked.
# Fedora's i686 libstdc++ keeps bits/c++config.h in a target directory g++ -m32
# does not search by itself.
string(REGEX MATCH "^[0-9]+" khr_gxx_major "${CMAKE_CXX_COMPILER_VERSION}")
set(KHR_CXX_TARGET_INCLUDE /usr/include/c++/${khr_gxx_major}/i686-redhat-linux
    CACHE PATH "i686 libstdc++ target headers")
target_compile_options(game PRIVATE
  $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti -fno-threadsafe-statics -isystem ${KHR_CXX_TARGET_INCLUDE}>)
# the redirected header copies come before the decomp's own (docs/port/memory.md)
target_include_directories(game PRIVATE ${KHR_REDIRECT}/include ${KHR_DECOMP}/include
  ${KHR_ROOT}/port/include)

# The port's own code linked with the game: the HAL (C for the original-assembly
# SDK routines, named for the routines they replace) and the runtime.
set(KHR_PORT_SOURCES
  port/gfx/g3d_geometry.c
  port/gpu/gpu2d.c
  port/gpu/gpu3d.c
  port/gpu/texdecode.c
  port/gpu/vram_map.c
  port/hal/bios.c
  port/hal/gx_mtx.c
  port/hal/math_sha1.c
  port/hal/mi_copy.c
  port/hal/msl_rt.c
  port/hal/os_context.c
  port/hal/os_cpu.c
  port/hal/os_irq.c
  port/movie/khr_movie.c
  port/movie/mobiclip_frame_core.cpp
  port/movie/mobiclip_reference.cpp
  port/render/khr_display.c
  port/render/khr_gl3d.c
  port/render/khr_gl_present.c
  port/render/khr_gx.c
  port/render/khr_render3d.c
  port/runtime/khr_alarm.c
  port/runtime/khr_arena.c
  port/runtime/khr_backup.c
  port/runtime/khr_card.c
  port/runtime/khr_codetables.c
  port/runtime/khr_dma.c
  port/runtime/khr_dsprot.c
  port/runtime/khr_fileid.c
  port/runtime/khr_trace.c
  port/runtime/khr_hw.c
  port/runtime/khr_irq.c
  port/runtime/khr_overlay.c
  port/runtime/khr_prof.c
  port/runtime/khr_pxi.c
  port/runtime/khr_romfill.c
  port/runtime/khr_shared.c
  port/runtime/khr_threads.c
  port/runtime/khr_tick.c
  port/runtime/khr_vram.c
  port/host/linux/context_ucontext.c
  port/host/linux/div_fixup.c
  port/host/linux/gl_offscreen.c
  port/host/linux/watch.c)
add_library(port OBJECT ${KHR_PORT_SOURCES})
target_compile_options(port PRIVATE ${KHR_ARCH_FLAGS} -fno-pie -fno-strict-aliasing -O1 -g -Wall
  $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti -fno-threadsafe-statics -isystem ${KHR_CXX_TARGET_INCLUDE}>)
# the 2D engines, the 3D and the movie decoder run every frame
set_source_files_properties(port/gpu/gpu2d.c port/gpu/vram_map.c port/gfx/g3d_geometry.c port/gpu/gpu3d.c
  port/gpu/texdecode.c port/render/khr_gl3d.c port/render/khr_gx.c
  port/movie/mobiclip_frame_core.cpp port/movie/mobiclip_reference.cpp PROPERTIES COMPILE_OPTIONS -O2)
target_include_directories(port PRIVATE port/include port/runtime port/hal)
target_link_libraries(port PRIVATE PkgConfig::SDL2 ${KHR_GLES2_LIB} ${KHR_EGL_LIB})
file(GENERATE OUTPUT ${KHR_LINK}/port_objects.txt CONTENT "$<JOIN:$<TARGET_OBJECTS:port>,\n>\n")

# Symbol resolution over the compiled objects: stubs, aliases, renamed copies.
file(GENERATE OUTPUT ${KHR_LINK}/game_objects.txt CONTENT "$<JOIN:$<TARGET_OBJECTS:game>,\n>\n")
execute_process(COMMAND ${CMAKE_C_COMPILER} -m32 -print-file-name=libc.so.6
                OUTPUT_VARIABLE KHR_LIBC OUTPUT_STRIP_TRAILING_WHITESPACE)
execute_process(COMMAND ${CMAKE_C_COMPILER} -m32 -print-file-name=libm.so.6
                OUTPUT_VARIABLE KHR_LIBM OUTPUT_STRIP_TRAILING_WHITESPACE)
find_library(KHR_SDL2_LIB NAMES SDL2-2.0 SDL2 PATHS /usr/lib NO_DEFAULT_PATH)
get_filename_component(KHR_SDL2_REAL ${KHR_SDL2_LIB} REALPATH)
add_custom_command(
  OUTPUT ${KHR_LINK}/stubs.c ${KHR_LINK}/aliases.ld ${KHR_LINK}/objects.rsp
         ${KHR_LINK}/link_report.json ${KHR_LINK}/link.stamp
  COMMAND ${Python3_EXECUTABLE} -m tools.gen link --decomp ${KHR_DECOMP}
          --objects ${KHR_LINK}/game_objects.txt --out ${KHR_LINK}
          --host-lib ${KHR_LIBC} --host-lib ${KHR_LIBM} --host-lib ${KHR_SDL2_REAL}
          --objcopy ${CMAKE_OBJCOPY} --port-objects ${KHR_LINK}/port_objects.txt
  DEPENDS game $<TARGET_OBJECTS:game> ${KHR_LINK}/game_objects.txt
          port $<TARGET_OBJECTS:port> ${KHR_LINK}/port_objects.txt
          ${KHR_ROOT}/tools/gen/link.py ${KHR_ROOT}/tools/gen/elf32.py
  WORKING_DIRECTORY ${KHR_ROOT}
  COMMENT "Resolving game symbols"
  VERBATIM)

add_executable(khrevita
  port/host/sdl2/main.c
  port/host/sdl2/video.c
  port/runtime/stub_support.c
  $<TARGET_OBJECTS:port>
  ${KHR_LINK}/stubs.c)
target_compile_options(khrevita PRIVATE ${KHR_ARCH_FLAGS} -fno-pie -O1 -g -Wall)
target_include_directories(khrevita PRIVATE port/runtime port/include)
target_link_options(khrevita PRIVATE ${KHR_ARCH_FLAGS} -no-pie -rdynamic
  "@${KHR_LINK}/objects.rsp" "${KHR_LINK}/aliases.ld")
target_link_libraries(khrevita PRIVATE PkgConfig::SDL2 ${KHR_GLES2_LIB} ${KHR_EGL_LIB} m)
set_property(TARGET khrevita APPEND PROPERTY LINK_DEPENDS
  ${KHR_LINK}/objects.rsp ${KHR_LINK}/aliases.ld ${KHR_LINK}/link.stamp)

# The 3D pipeline's tests (port/tests/g3d_test.c): hand-written command streams through the geometry
# engine and the GX hook, drawn by the reference rasteriser and the GL ES 2 renderer.
enable_testing()
add_executable(g3d_test
  port/tests/g3d_test.c
  port/gfx/g3d_geometry.c
  port/gpu/gpu3d.c
  port/gpu/texdecode.c
  port/render/khr_gl3d.c
  port/render/khr_gx.c
  port/runtime/khr_hw.c
  port/runtime/khr_vram.c
  port/gpu/vram_map.c
  port/host/linux/gl_offscreen.c)
target_compile_options(g3d_test PRIVATE ${KHR_ARCH_FLAGS} -fno-pie -O1 -g -Wall)
target_include_directories(g3d_test PRIVATE port/include port/runtime)
target_link_options(g3d_test PRIVATE ${KHR_ARCH_FLAGS} -no-pie)
target_link_libraries(g3d_test PRIVATE ${KHR_GLES2_LIB} ${KHR_EGL_LIB} m)
add_test(NAME g3d_test COMMAND g3d_test)
