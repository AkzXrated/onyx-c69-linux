#!/usr/bin/env bash
# Reproducible kernel + DTB + ABL shim + boot.img builder for Onyx Boox C69HD.
# NEVER flashes anything to eMMC — only outputs an Android v2 boot image for
# safe RAM testing via `fastboot boot`.
#
# Usage:
#   scripts/build_kernel.sh [options]
#     --src DIR          Kernel source tree (default: ./linux)
#     --out DIR          Kernel build output dir (default: ./build)
#     --config FILE      Seed .config to copy before olddefconfig (default: use --out/.config)
#     --apply-patches    Apply repo patches/ and copy DTS + custom drivers into --src
#     --initramfs FILE   Embedded gzipped cpio initramfs (default: ./out/initramfs.cpio.gz)
#     --stock-dtb FILE   Stock DTB for ABL ufdt check (default: extracted from backup/boot_a.img)
#     --cmdline STR      Boot cmdline (default: v28 production cmdline)
#     --output FILE      Output boot image path (default: ./out/c69-mainline-shim-test.img)
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$REPO_ROOT/linux"
BUILD="$REPO_ROOT/build"
SEED_CONFIG=""
APPLY_PATCHES=0
INITRAMFS="$REPO_ROOT/out/initramfs.cpio.gz"
STOCK_DTB=""
CMDLINE="console=tty0 loglevel=7 ignore_loglevel rdinit=/init root=PARTLABEL=userdata panic=10"
OUTPUT="$REPO_ROOT/out/c69-mainline-shim-test.img"
ARCH_NAME="arm64"
CROSS="aarch64-linux-gnu-"
SHIM_IMAGE_SIZE="0x03800000"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --src) SRC="$(realpath "$2")"; shift 2 ;;
        --out) BUILD="$(realpath -m "$2")"; shift 2 ;;
        --config) SEED_CONFIG="$(realpath "$2")"; shift 2 ;;
        --apply-patches) APPLY_PATCHES=1; shift ;;
        --initramfs) INITRAMFS="$(realpath "$2")"; shift 2 ;;
        --stock-dtb) STOCK_DTB="$(realpath "$2")"; shift 2 ;;
        --cmdline) CMDLINE="$2"; shift 2 ;;
        --output) OUTPUT="$(realpath -m "$2")"; shift 2 ;;
        -h|--help) sed -n '2,16p' "$0"; exit 0 ;;
        *) echo "Unknown argument: $1" >&2; exit 1 ;;
    esac
done

WORK="$(mktemp -d /tmp/c69_build.XXXXXX)"
trap 'rm -rf "$WORK"' EXIT

if [[ ! -f "$INITRAMFS" ]]; then
    echo "ERROR: initramfs not found: $INITRAMFS" >&2
    exit 1
fi

# Extract stock DTB from local backup/boot_a.img if not supplied
if [[ -z "$STOCK_DTB" ]]; then
    if [[ -f "$REPO_ROOT/backup/boot_a.img" ]]; then
        STOCK_DTB="$WORK/stock.dtb"
        python3 - "$REPO_ROOT/backup/boot_a.img" "$STOCK_DTB" <<'PY'
import struct, sys
b = open(sys.argv[1], "rb").read()
pg = struct.unpack("<I", b[36:40])[0]
ksz = struct.unpack("<I", b[8:12])[0]
rsz = struct.unpack("<I", b[16:20])[0]
ssz = struct.unpack("<I", b[24:28])[0]
dsz = struct.unpack("<I", b[1648:1652])[0]
off = (1 + (ksz + pg - 1) // pg + (rsz + pg - 1) // pg + (ssz + pg - 1) // pg) * pg
open(sys.argv[2], "wb").write(b[off:off + dsz])
PY
    else
        echo "ERROR: pass --stock-dtb (backup/boot_a.img not found)" >&2
        exit 1
    fi
fi

# Optionally apply our repo patches + copy custom DTS/drivers into a clean kernel tree
if [[ "$APPLY_PATCHES" -eq 1 ]]; then
    echo "==> Applying Onyx C69HD patches and copying custom files into $SRC"
    for p in \
        dsi-host-c69.patch \
        dsi-phy-14nm-c69.patch \
        panel-kconfig-makefile.patch \
        misc-kconfig-makefile.patch \
        power-supply-kconfig-makefile.patch
    do
        patch -d "$SRC" -p1 --forward < "$REPO_ROOT/patches/$p"
    done
    cp "$REPO_ROOT/dts/qcs2290-onyx-c69.dts" "$SRC/arch/arm64/boot/dts/qcom/qcs2290-onyx-c69.dts"
    cp "$REPO_ROOT/patches/panel-onyx-c69-stub.c" "$SRC/drivers/gpu/drm/panel/panel-onyx-c69-stub.c"
    cp "$REPO_ROOT/patches/onyx-c69-tps6518x.c" "$SRC/drivers/misc/onyx-c69-tps6518x.c"
    cp "$REPO_ROOT/patches/onyx-c69-smblite-chg.c" "$SRC/drivers/power/supply/onyx-c69-smblite-chg.c"
fi

mkdir -p "$BUILD" "$(dirname "$OUTPUT")"

# Configure kernel
if [[ -n "$SEED_CONFIG" ]]; then
    cp "$SEED_CONFIG" "$BUILD/.config"
fi
if [[ ! -f "$BUILD/.config" ]]; then
    echo "ERROR: no .config in $BUILD — pass --config" >&2
    exit 1
fi
"$SRC/scripts/config" --file "$BUILD/.config" --set-str CONFIG_INITRAMFS_SOURCE "$INITRAMFS"
make -C "$SRC" O="$BUILD" ARCH="$ARCH_NAME" CROSS_COMPILE="$CROSS" olddefconfig

echo "==> Building Image and qcs2290-onyx-c69.dtb"
make -C "$SRC" O="$BUILD" ARCH="$ARCH_NAME" CROSS_COMPILE="$CROSS" -j"$(nproc)" Image qcom/qcs2290-onyx-c69.dtb

DTB_OUT="$BUILD/arch/arm64/boot/dts/qcom/qcs2290-onyx-c69.dtb"
IMG_OUT="$BUILD/arch/arm64/boot/Image"

# Check Image + 2 MiB alignment fits inside shim image_size
python3 - "$IMG_OUT" "$SHIM_IMAGE_SIZE" <<'PY'
import os, struct, sys
b = open(sys.argv[1], "rb").read(64)
hdr_sz = struct.unpack("<Q", b[16:24])[0]
file_sz = os.path.getsize(sys.argv[1])
shim_sz = int(sys.argv[2], 16)
need = 0x200000 + max(hdr_sz, file_sz)
print(f"    Image: {file_sz/1048576:.2f} MiB, hdr image_size: {hdr_sz/1048576:.2f} MiB, shim: {shim_sz/1048576:.2f} MiB")
if need > shim_sz:
    raise SystemExit(f"ERROR: need {need/1048576:.2f} MiB > shim {shim_sz/1048576:.2f} MiB")
PY

# Assemble DTB-override shim
echo "==> Building ARM64 DTB-override shim"
cat > "$WORK/dtb_shim.S" <<EOF
.section .text.head, "ax"
.global _start
_start:
    b       real_start
    .long   0
    .quad   0
    .quad   $SHIM_IMAGE_SIZE
    .quad   0x0000000a
    .quad   0
    .quad   0
    .quad   0
    .ascii  "ARM\x64"
    .long   0

real_start:
    adr     x0, _dtb_start
    mov     x1, xzr
    mov     x2, xzr
    mov     x3, xzr
    b       _kernel_start

.balign 0x1000
_dtb_start:
    .incbin "$DTB_OUT"
_dtb_end:

.balign 0x200000
_kernel_start:
    .incbin "$IMG_OUT"
_kernel_end:
EOF
"${CROSS}gcc" -c -o "$WORK/dtb_shim.o" "$WORK/dtb_shim.S"
"${CROSS}objcopy" -O binary "$WORK/dtb_shim.o" "$WORK/dtb_shim.bin"
gzip -9 -c "$WORK/dtb_shim.bin" > "$WORK/dtb_shim.bin.gz"

# Empty ramdisk so embedded CONFIG_INITRAMFS_SOURCE is the single source of truth
printf '' | cpio -o -H newc 2>/dev/null | gzip -9 > "$WORK/empty.cpio.gz"

echo "==> Packing Android v2 boot image: $OUTPUT"
mkbootimg \
    --header_version 2 \
    --kernel "$WORK/dtb_shim.bin.gz" \
    --ramdisk "$WORK/empty.cpio.gz" \
    --dtb "$STOCK_DTB" \
    --cmdline "$CMDLINE" \
    --base 0x0 \
    --kernel_offset 0x8000 \
    --ramdisk_offset 0x01000000 \
    --tags_offset 0x100 \
    --pagesize 4096 \
    --os_version 11.0.0 \
    --os_patch_level 2021-08 \
    -o "$OUTPUT"

sha256sum "$OUTPUT"
ls -lh "$OUTPUT"
echo "==> Done (RAM-test only: fastboot boot $OUTPUT)"
