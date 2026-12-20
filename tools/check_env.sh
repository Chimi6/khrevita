#!/usr/bin/env bash
# Checks the 32-bit build environment. Run inside the khrevita container.
fail=0
miss() { echo "missing: $1"; fail=1; }
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cat > "$tmp/t.c" <<'C'
#include <stdio.h>
int main(void) { printf("ok\n"); return 0; }
C
gcc -m32 "$tmp/t.c" -o "$tmp/t" >/dev/null 2>&1 || miss "gcc -m32 (32-bit compile and link)"

export PKG_CONFIG_PATH=/usr/lib/pkgconfig
if sdl=$(pkg-config --cflags --libs sdl2 2>/dev/null); then
    cat > "$tmp/s.c" <<'C'
#include <SDL.h>
int main(void) { return SDL_Init(0) < 0; }
C
    # shellcheck disable=SC2086
    gcc -m32 "$tmp/s.c" -o "$tmp/s" $sdl >/dev/null 2>&1 || miss "sdl2 (i686 link with -m32)"
else
    miss "sdl2 (pkg-config)"
fi

for t in cmake ninja python3 pytest; do
    command -v "$t" >/dev/null 2>&1 || miss "$t"
done
if command -v python3 >/dev/null 2>&1; then
    python3 -c 'import sys; sys.exit(0 if sys.version_info >= (3, 11) else 1)' || miss "python3 3.11 or newer"
fi

[ "$fail" -eq 0 ] || exit 1
echo "environment OK"
