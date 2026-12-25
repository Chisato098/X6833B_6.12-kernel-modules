#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

fail() { echo "ERROR: $*" >&2; exit 1; }
[[ $# == 3 ]] || fail 'usage: build_x6833b_modules.sh KERNEL_SRC KERNEL_OUT DIST'
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
src=$(realpath -e -- "$1")
out=$(realpath -e -- "$2")
dist=$(realpath -m -- "$3")
bsp=$src/kernel_device_modules-6.12/drivers/misc/mediatek/flashlight
driver=$root/flashlight/flashlights-aw36515

for path in "$root" "$src" "$out" "$dist"; do
    [[ $path != *[[:space:]]* ]] || fail "Kbuild path contains whitespace: $path"
done
for tree in "$root" "$src" "$out"; do
    [[ $dist != / && $dist != "$tree" && $dist != "$tree/"* ]] || fail 'DIST must be outside the source and Kbuild trees'
done
for input in .config Module.symvers include/config/kernel.release scripts/sign-file \
    certs/signing_key.pem certs/signing_key.x509; do
    [[ -s $out/$input ]] || fail "Missing $out/$input; build the signed 6.12 kernel first"
done
grep -Eq '^6\.12\.' "$out/include/config/kernel.release" || fail 'Expected a 6.12 kernel build'
grep -Fxq 'CONFIG_ARM64=y' "$out/.config" || fail 'Expected an arm64 kernel build'
grep -Fxq 'CONFIG_MODVERSIONS=y' "$out/.config" || fail 'Module symbol versions are required'
if grep -q $'\tflashlight_dev_register_by_device_id\t' "$out/Module.symvers"; then
    fail 'The kernel already exports the flashlight core; this build provides its own BSP core module'
fi

mkdir -p "$dist"
work=$(mktemp -d -- "$dist/.build.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
cp "$bsp"/flashlight-{core,device}.c "$bsp"/flashlight{,-core,-dt}.h "$work/"
cp "$driver/flashlights-aw36515.c" "$work/"
mkdir "$work/pn553"
cp "$root"/nfc/pn553/{Kbuild,*.c,*.h} "$work/pn553/"
cat > "$work/Kbuild" <<'KBUILD'
obj-m := flashlight.o flashlights-aw36515.o pn553/
flashlight-y := flashlight-core.o flashlight-device.o
KBUILD
make -C "$src" O="$out" M="$work" ARCH=arm64 LLVM="${LLVM:-1}" \
    -j"${JOBS:-$(nproc)}" modules

hash=$(sed -n 's/^CONFIG_MODULE_SIG_HASH="\(.*\)"$/\1/p' "$out/.config")
[[ -n $hash ]] || fail 'Kernel module signature hash is missing'
for name in flashlight.ko flashlights-aw36515.ko pn553/nfc_i2c.ko; do
    test -s "$work/$name"
    "$out/scripts/sign-file" "$hash" "$out/certs/signing_key.pem" \
        "$out/certs/signing_key.x509" "$work/$name"
    if command -v modinfo >/dev/null; then
        [[ $(modinfo -F vermagic "$work/$name") == "$(cat "$out/include/config/kernel.release") "* ]]
        [[ -n $(modinfo -F signer "$work/$name") ]]
    fi
done
if command -v modinfo >/dev/null; then
    modinfo -F alias "$work/pn553/nfc_i2c.ko" | grep -Fx 'of:N*T*Cnxp,pn544'
    modinfo -F alias "$work/pn553/nfc_i2c.ko" | grep -Fx 'i2c:pn553'
fi
cp "$work"/{flashlight.ko,flashlights-aw36515.ko,pn553/nfc_i2c.ko,Module.symvers} "$dist/"
