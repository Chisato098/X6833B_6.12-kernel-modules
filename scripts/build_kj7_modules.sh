#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

usage() {
    cat <<'USAGE'
Usage: build_kj7_modules.sh --kernel-src DIR --kernel-out DIR --output DIR [options]

  --clang-bin DIR       Matching LLVM toolchain bin directory (otherwise PATH)
  --extra-symbols FILE  BSP Module.symvers; may be repeated
  --modules LIST       Space-separated: panel-nt37703a panel-rm69220 nfc touch touch-ft3683g flashlight
                       Defaults to all six modules
  --jobs N             Parallel build jobs (defaults to nproc)
  --help               Show this help

Requires an already-built arm64 kernel and its original Module.symvers.
This script builds external modules only. It does not build or flash a kernel.
USAGE
}
fail() { echo "ERROR: $*" >&2; exit 1; }

kernel_src=
kernel_out=
output=
clang_bin=
jobs=$(nproc)
modules='panel-nt37703a panel-rm69220 nfc touch touch-ft3683g flashlight'
extra_symbols=()
while (($#)); do
    case "$1" in
        --help|-h) usage; exit 0 ;;
        --kernel-src|--kernel-out|--output|--clang-bin|--extra-symbols|--modules|--jobs)
            (($# >= 2)) && [[ -n $2 ]] || fail "Missing value for $1"
            case "$1" in
                --kernel-src) kernel_src=$2 ;;
                --kernel-out) kernel_out=$2 ;;
                --output) output=$2 ;;
                --clang-bin) clang_bin=$2 ;;
                --extra-symbols) extra_symbols+=("$2") ;;
                --modules) modules=$2 ;;
                --jobs) jobs=$2 ;;
            esac
            shift 2 ;;
        *) fail "Unknown argument: $1" ;;
    esac
done
[[ -n $kernel_src && -n $kernel_out && -n $output ]] || { usage >&2; exit 1; }
[[ $jobs =~ ^[1-9][0-9]*$ ]] || fail 'Jobs must be a positive integer'
source_root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
kernel_src=$(realpath -e -- "$kernel_src")
kernel_out=$(realpath -e -- "$kernel_out")
output=$(realpath -m -- "$output")
[[ $output != / ]] || fail 'Output cannot be the filesystem root'
for path in "$source_root" "$kernel_src" "$kernel_out" "$output"; do
    [[ $path != *[[:space:]]* ]] || fail "Kbuild paths cannot contain whitespace: $path"
done
for path in "$source_root" "$kernel_src" "$kernel_out"; do
    [[ $output != "$path" && $output != "$path/"* ]] || fail "Output must be outside $path"
    [[ $path != "$output/"* ]] || fail "Output cannot contain $path"
done
[[ -f $kernel_src/Makefile ]] || fail 'Kernel source Makefile is missing'
for file in .config Module.symvers include/config/auto.conf include/config/kernel.release include/generated/autoconf.h; do
    [[ -s $kernel_out/$file ]] || fail "Prepared kernel output is missing $file"
done
grep -qx 'CONFIG_ARM64=y' "$kernel_out/.config" || fail 'Kernel output is not configured for arm64'
grep -qx 'CONFIG_MODULES=y' "$kernel_out/.config" || fail 'Kernel modules are disabled'
if [[ -n $clang_bin ]]; then
    clang_bin=$(realpath -e -- "$clang_bin")
    export PATH="$clang_bin:$PATH"
fi
for tool in clang ld.lld llvm-ar llvm-nm llvm-objcopy; do
    command -v "$tool" >/dev/null || fail "Missing tool: $tool"
done
for i in "${!extra_symbols[@]}"; do
    path=$(realpath -e -- "${extra_symbols[i]}")
    [[ -s $path && $path != *[[:space:]]* ]] || fail "Invalid Module.symvers: $path"
    extra_symbols[i]=$path
done
read -r -a selected <<< "$modules"
((${#selected[@]})) || fail 'No modules selected'
outputs=()
for name in "${selected[@]}"; do
    case "$name" in
        panel-nt37703a) outputs+=(display/mtk_drm_panels/nt37703a_fhdp_dsi_vdo_dsc_tm_tm_120hz_kj7.ko) ;;
        panel-rm69220) outputs+=(display/mtk_drm_panels/rm69220_fhdp_dsi_vdo_dsc_csot_csot_120hz_kj7.ko) ;;
        nfc) outputs+=(nfc/st21nfc/st21nfc.ko) ;;
        touch) outputs+=(touchscreen/gt9916_common/gt9916_common.ko) ;;
        touch-ft3683g) outputs+=(touchscreen/focaltech_ft3683g/focaltech_ft3683g.ko) ;;
        flashlight) outputs+=(flashlight/flashlights-aw36515/flashlights-aw36515.ko) ;;
        *) fail "Unknown module: $name" ;;
    esac
done
[[ -z ${KBUILD_MODPOST_WARN:-} ]] || fail 'KBUILD_MODPOST_WARN must not bypass unresolved symbols'
[[ -z ${KBUILD_MODPOST_NOFINAL:-} ]] || fail 'KBUILD_MODPOST_NOFINAL must not skip module linking'

mkdir -p -- "$output"
work=$(mktemp -d -- "$output/.build.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
# Keep generated objects and Kbuild metadata out of the source checkout.
tar -C "$source_root" --exclude=.git --exclude='*.o' --exclude='*.ko' \
    --exclude='*.mod' --exclude='*.mod.c' --exclude='.*.cmd' \
    --exclude=Module.symvers --exclude=modules.order --exclude=.tmp_versions \
    -cf - . | tar -C "$work" -xf -
make -j"$jobs" -C "$kernel_src" O="$kernel_out" M="$work" \
    ARCH=arm64 LLVM=1 LLVM_IAS=1 \
    KJ7_MODULES="${selected[*]}" KBUILD_EXTRA_SYMBOLS="${extra_symbols[*]}" modules
for rel in "${outputs[@]}"; do
    [[ -s $work/$rel ]] || fail "Build did not produce $rel"
done
for rel in "${outputs[@]}"; do
    cp -- "$work/$rel" "$output/$(basename -- "$rel")"
done
cp -- "$work/Module.symvers" "$output/Module.symvers"
printf 'Built modules for %s in %s\n' "$(cat "$kernel_out/include/config/kernel.release")" "$output"
