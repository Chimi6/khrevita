#!/usr/bin/env bash
# PS Vita build in VitaSDK's container image (podman, else docker; no sudo; docs/port/vita.md).
#   tools/vita.sh build          configure and build build/vita/khrevita.vpk
#   tools/vita.sh run <cmd...>   one command in the container, from the repo root
set -euo pipefail
# (one exact image: THIRD_PARTY.md lists the libraries it puts in the package. After a change, check that list again)
IMAGE=${KHR_VITASDK_IMAGE:-docker.io/vitasdk/vitasdk@sha256:8bb36fa8f0d5a781224ec17df7cbdc29e236f1ecb9aef2d9a73f3d2073be70c3}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
# the parent directory too: a worktree's .git and the submodule's object alternates live there
MOUNT=$(dirname "$ROOT")
if command -v podman >/dev/null; then
    ENGINE=(podman)
elif command -v docker >/dev/null; then
    ENGINE=(docker) # (as the user, or what it builds would be root's)
    AS_USER=(--user "$(id -u):$(id -g)" -e HOME=/tmp)
else
    echo "This needs podman (or docker): see the README, \"Building it yourself\"." >&2
    exit 1
fi
run() {
    "${ENGINE[@]}" run --rm ${AS_USER[@]+"${AS_USER[@]}"} --security-opt label=disable -v "$MOUNT:$MOUNT" -w "$ROOT" -e GIT_CONFIG_COUNT=1 -e GIT_CONFIG_KEY_0=safe.directory \
        -e GIT_CONFIG_VALUE_0='*' "$IMAGE" "$@"
}
case "${1:-}" in
build)
    # which of the decompilation's files need which flags: known for the revision this repository names; after a change of it,
    # tools/container.sh run python3 -m tools.gen survey finds them anew
    if [ ! -f "$ROOT/build/gen/compile_survey.json" ]; then
        mkdir -p "$ROOT/build/gen"
        cp "$ROOT/tools/gen/known_survey.json" "$ROOT/build/gen/compile_survey.json"
    fi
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
