#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
src=${AUX_SRC:-$PWD/AuxiliaryOS}
build=${AUX_BUILD:-${WARSAW_OUT:-$PWD/out/warsaw-worktree}/build-warsaw}
mkdir -p out/p0
if [[ ${1:-} == --test ]]; then
    mono=$src/libs/monocypher/upstream/src
    gcc -O2 -ffunction-sections -Wl,--gc-sections -I"$src/include" -I"$mono" \
        -I"$mono/optional" auxos/p0-copy.c "$src"/user/libauxinstall/{sha256,wire,crypto}.c \
        "$mono/monocypher.c" -o out/p0/host-copy
    python3 tests/p0-copy.py
fi
aarch64-linux-gnu-gcc -std=gnu23 -Wall -Wextra -Werror -O2 -ffreestanding \
    -nostdlib -nostdinc -fstack-protector-strong -fshort-wchar -mno-outline-atomics \
    -include "$build/include/generated/autoconf.h" -I"$build/include" \
    -I"$src/include" -I"$src/include/stdc" -I"$src/include/arch" -I"$src/include/arch/arm64" \
    -DUSER -DPAGE_SIZE_BITS=12 -DPHY_ADDR_BITS=48 -fPIC -pie \
    -Wl,-e,user_start,--hash-style=sysv,-dynamic-linker,/lib/ld.so,--allow-shlib-undefined \
    "$build/user/start.c.o" auxos/p0-copy.c "$build/user/libauxinstall.a" \
    "$build/libs/monocypher/builtin.a" "$build/user/libc.so" -lgcc -o out/p0/p0-copy
(
    cd out/p0
    printf 'p0-copy\n' | cpio -o -H newc --owner=0:0 > p0-tools.cpio
    cat "$build/initramfs.cpio" p0-tools.cpio > p0-initramfs.cpio
)
