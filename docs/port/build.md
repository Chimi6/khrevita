# Build environment

All native builds happen in a distrobox container named `khrevita`, based on
`registry.fedoraproject.org/fedora-toolbox:44` (that tag exists; no fallback was needed).
The host is an immutable Fedora with no sudo, so nothing is installed on the host.

## Commands

    tools/container.sh create        # make the container and install packages
    tools/container.sh enter         # interactive shell inside it
    tools/container.sh run <cmd...>  # run one command inside, from the repo root
    tools/container.sh run tools/check_env.sh   # prints "environment OK" when ready

## Packages

    gcc gcc-c++ libstdc++-devel.i686 glibc-devel.i686 libgcc.i686 libatomic.i686 sdl2-compat-devel.i686
    mesa-libGL-devel.i686 pkgconf-pkg-config cmake ninja-build python3 python3-pytest

Deviation from the original list: `libatomic.i686` was added. Without it
`gcc -m32` fails to link (`cannot find /usr/lib/libatomic.so.1.2.0`).
All other names resolved unchanged on the image. The SDL2 package is the
`sdl2-compat` shim over SDL3; `pkg-config sdl2` works with
`PKG_CONFIG_PATH=/usr/lib/pkgconfig` (the i686 `.pc` files live there).

`gcc-c++` and `libstdc++-devel.i686` were added after the container was first made
(the decomp has five `.cpp` units); install them in an existing container with
`tools/container.sh enter` then `sudo dnf install gcc-c++ libstdc++-devel.i686`.

As of 2026-12-20 the container has `gcc-c++` and `libstdc++-devel.i686`. For
`g++ -m32` add `-isystem /usr/include/c++/16/i686-redhat-linux` (otherwise
`bits/c++config.h` is not found); with it `g++ -m32` builds and runs. The build
compiles the five ov022 `.cpp` units and the port's movie decoder with it
(`KHR_CXX_TARGET_INCLUDE` in `CMakeLists.txt`, from the g++ major version).

## Disk use

Check with `podman system df`. After creating the container the host's whole podman
store showed images 23.8 GB (shared with other containers) and containers 7.6 GB;
the khrevita container is one image plus its package layer.

## Native compile flags

    -m32 -fsigned-char -fno-strict-aliasing -fwrapv -std=gnu99 -O2 -g

These match the DS's 32-bit ARM layout and char/overflow behaviour that the decomp assumes.

## Native build of the game

    tools/container.sh run python3 -m tools.gen survey   # once, the flags list needs it
    tools/container.sh run cmake -S . -B build/linux -G Ninja
    tools/container.sh run ninja -C build/linux
    tools/container.sh run build/linux/khrevita

Details, flags and symbol resolution: `docs/port/link.md`. The `-fcommon`,
`-fno-pie` and `-w` additions to the flags above are explained there.

## PS Vita

`tools/vita.sh build` (VitaSDK's container image under podman): `docs/port/vita.md`.
