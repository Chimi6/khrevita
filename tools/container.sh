#!/usr/bin/env bash
# Manage the khrevita build container (distrobox).
set -euo pipefail
NAME=khrevita
IMAGE=registry.fedoraproject.org/fedora-toolbox:44
PACKAGES="gcc gcc-c++ libstdc++-devel.i686 glibc-devel.i686 libgcc.i686 libatomic.i686 sdl2-compat-devel.i686 mesa-libGL-devel.i686 pkgconf-pkg-config cmake ninja-build python3 python3-pytest"
ROOT=$(cd "$(dirname "$0")/.." && pwd)

case "${1:-}" in
create)
    distrobox create --yes --name "$NAME" --image "$IMAGE" \
        --additional-packages "$PACKAGES"
    # first enter runs the package install
    distrobox enter "$NAME" -- true
    ;;
enter)
    exec distrobox enter "$NAME"
    ;;
run)
    shift
    [ $# -gt 0 ] || { echo "usage: $0 run <cmd...>" >&2; exit 2; }
    cd "$ROOT"
    exec distrobox enter "$NAME" -- "$@"
    ;;
*)
    echo "usage: $0 create|enter|run <cmd...>" >&2
    exit 2
    ;;
esac
