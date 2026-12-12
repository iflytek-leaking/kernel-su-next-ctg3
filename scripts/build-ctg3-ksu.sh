#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0
# Configure/validate KernelSU-Next on the CTG3 vendor kernel; never flashes.
set -euo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
OUT=${OUT_DIR:-"$ROOT/out/ctg3-ksu"}
JOBS=${JOBS:-2}
if [[ -n ${LLVM_BIN:-} ]]; then
    export PATH="$LLVM_BIN:$PATH"
fi

usage() {
    printf '%s\n' \
        "Usage: bash scripts/build-ctg3-ksu.sh [config|driver|dtbs|image]" \
        "Environment: LLVM_BIN, OUT_DIR, JOBS (default 2), LLD_THREADS, BASE_DEFCONFIG" \
        "Example: LLVM_BIN=/usr/lib/llvm-17/bin bash scripts/build-ctg3-ksu.sh image" \
        "Use a native arm64 or cross-capable Clang toolchain on PATH." \
        "driver also compiles every manual hook call site." \
        "image builds a raw Image only, not a flashable boot.img."
}

mode=${1:-driver}
case "$mode" in
    config|driver|dtbs|image) ;;
    -h|--help) usage; exit 0 ;;
    *) usage >&2; exit 2 ;;
esac
if [[ $# -gt 1 || ! $JOBS =~ ^[1-9][0-9]*$ ||
      ( -n ${LLD_THREADS:-} && ! $LLD_THREADS =~ ^[1-9][0-9]*$ ) ]]; then
    usage >&2
    exit 2
fi
for tool in make clang ld.lld llvm-ar llvm-nm llvm-objcopy llvm-objdump \
            llvm-readelf llvm-strip flex bison bc; do
    command -v "$tool" >/dev/null || {
        printf 'Missing build tool: %s\n' "$tool" >&2
        exit 1
    }
done

mkdir -p -- "$OUT"
OUT=$(cd -- "$OUT" && pwd -P)
if [[ $OUT == "$ROOT" ]]; then
    printf 'Use a separate OUT_DIR, not the source root.\n' >&2
    exit 1
fi
kmake=(make -C "$ROOT" O="$OUT" ARCH=arm64 LLVM=1 LLVM_IAS=1)
# -j only limits make jobs; LLD otherwise chooses its own thread count.
if [[ -n ${LLD_THREADS:-} ]]; then
    kmake+=("LD=ld.lld --threads=$LLD_THREADS")
fi

# Always merge the small, auditable KSU fragment after the device config.
"${kmake[@]}" "${BASE_DEFCONFIG:-rockchip_defconfig}"
"${kmake[@]}" ctg3_ksu.config
"${kmake[@]}" olddefconfig
for setting in CONFIG_KSU=y CONFIG_KSU_MANUAL_HOOK=y \
               CONFIG_SECURITY_SELINUX=y; do
    if ! grep -Fxq "$setting" "$OUT/.config"; then
        printf 'Required configuration not enabled: %s\n' "$setting" >&2
        exit 1
    fi
done
if grep -Eq '^CONFIG_KSU_(DEBUG|DISABLE_MANAGER|DISABLE_POLICY|KPROBES_HOOK|SYSCALL_TABLE_HOOK)=y$' "$OUT/.config"; then
    printf 'Unexpected KernelSU hook/security configuration.\n' >&2
    exit 1
fi

case "$mode" in
    config) ;;
    driver)
        # Build SELinux first to generate its private class headers and
        # validate the interfaces consumed by KernelSU.
        "${kmake[@]}" -j"$JOBS" prepare scripts
        "${kmake[@]}" -j"$JOBS" security/selinux/
        "${kmake[@]}" -j"$JOBS" fs/exec.o fs/open.o fs/stat.o \
            fs/read_write.o kernel/reboot.o drivers/input/input.o
        "${kmake[@]}" -j"$JOBS" drivers/kernelsu/
        ;;
    dtbs)
        # The requested target is CTG3 v1. Do not imply support for CTG30
        # variants; their separate device tree currently has a missing header.
        "${kmake[@]}" -j"$JOBS" rockchip/ctg3-v1.dtb
        ;;
    image)
        "${kmake[@]}" -j"$JOBS" Image
        ;;
esac
printf 'Completed %s validation. Output: %s\n' "$mode" "$OUT"
