#!/usr/bin/env bash
# PS Vita build in VitaSDK's container image (podman, no sudo; docs/port/vita.md).
#   tools/vita.sh build          configure and build build/vita/khrevita.vpk
#   tools/vita.sh run <cmd...>   one command in the container, from the repo root
set -euo pipefail
IMAGE=${KHR_VITASDK_IMAGE:-docker.io/vitasdk/vitasdk:latest}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
# the parent directory too: a worktree's .git and the submodule's object alternates live there
MOUNT=$(dirname "$ROOT")
run() {
    podman run --rm --security-opt label=disable -v "$MOUNT:$MOUNT" -w "$ROOT" -e GIT_CONFIG_COUNT=1 -e GIT_CONFIG_KEY_0=safe.directory \
        -e GIT_CONFIG_VALUE_0='*' "$IMAGE" "$@"
}
case "${1:-}" in
build)
    run sh -c 'cmake -S . -B build/vita -G Ninja -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake >/dev/null && ninja -C build/vita'
    ;;
run)
    shift
    run "$@"
    ;;
*)
    echo "usage: $0 build|run <cmd...>" >&2
    exit 2
    ;;
esac
