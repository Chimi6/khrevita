#!/usr/bin/env bash
# armhf Linux build of the port, run under qemu-user (docs/port/arm.md): ARM problems in the game's
# code show up on the PC, without the Vita. Debian's cross GCC and armhf SDL2/GL ES in podman (no sudo).
#   tools/arm.sh image             build the image (localhost/khrevita-armhf, ~1.2 GB) once
#   tools/arm.sh build             configure and build build/arm/khrevita (and g3d_test)
#   tools/arm.sh run <args...>     build/arm/khrevita <args...> under qemu-arm (environment: KHR_* passed on)
#   tools/arm.sh test              the ARM context switch's tests and g3d_test under qemu-arm
#   tools/arm.sh sh <cmd...>       any command in the container, from the repo root
set -euo pipefail
IMAGE=${KHR_ARM_IMAGE:-localhost/khrevita-armhf:latest}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
# the parent directory too: a worktree's .git and the submodule's object alternates live there
MOUNT=$(dirname "$ROOT")
envs=()
for v in $(compgen -e); do
    case "$v" in KHR_*|QEMU_*) envs+=(-e "$v") ;; esac
done
run() {
    podman run --rm --security-opt label=disable -v "$MOUNT:$MOUNT" -w "$ROOT" -e GIT_CONFIG_COUNT=1 \
        -e GIT_CONFIG_KEY_0=safe.directory -e GIT_CONFIG_VALUE_0='*' "${envs[@]}" "$IMAGE" "$@"
}
case "${1:-}" in
image)
    # podman run + commit: apt-get install stopped without a message under podman build (exit 100)
    podman rm -f khrevita-armhf-setup >/dev/null 2>&1 || true
    podman run --name khrevita-armhf-setup docker.io/library/debian:trixie-slim sh -c '
        dpkg --add-architecture armhf && apt-get update -qq &&
        DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends \
          gcc-arm-linux-gnueabihf g++-arm-linux-gnueabihf cmake ninja-build python3 python3-pytest pkgconf git \
          libsdl2-dev:armhf libgles-dev:armhf libegl-dev:armhf qemu-user gdb-multiarch >/dev/null &&
        rm -rf /var/lib/apt/lists/*'
    podman commit -q khrevita-armhf-setup "$IMAGE" >/dev/null
    podman rm khrevita-armhf-setup >/dev/null
    podman rmi docker.io/library/debian:trixie-slim >/dev/null 2>&1 || true   # its layers stay in the image
    ;;
build)
    run sh -c 'cmake -S . -B build/arm -G Ninja -DCMAKE_TOOLCHAIN_FILE=tools/arm/armhf.cmake >/dev/null && ninja -C build/arm'
    ;;
run)
    shift
    run sh -c 'ulimit -c 0; exec qemu-arm -L /usr/arm-linux-gnueabihf build/arm/khrevita "$@"' sh "$@"
    ;;
test)
    run sh -c 'ulimit -c 0; qemu-arm -L /usr/arm-linux-gnueabihf build/arm/context_arm_test &&
               KHR_RENDER3D=soft qemu-arm -L /usr/arm-linux-gnueabihf build/arm/g3d_test &&
               qemu-arm -L /usr/arm-linux-gnueabihf build/arm/sound_test &&
               if ls build/g3d/*.g3d >/dev/null 2>&1; then
                   qemu-arm -L /usr/arm-linux-gnueabihf build/arm/g3d_replay build/g3d/*.g3d; fi'
    ;;
sh)
    shift
    run "$@"
    ;;
*)
    echo "usage: $0 image|build|run <args...>|test|sh <cmd...>" >&2
    exit 2
    ;;
esac
