#!/usr/bin/env bash
# Repeatable Linux 7.3.y LTS updater for Onyx Boox C69HD.
# Checks kernel.org for the newest 7.3.y release, rebases branch c69-7.3
# onto that tag in the linux-7.3 worktree, builds a RAM-test boot image,
# and prints a summary report.
#
# SAFETY: NEVER flashes boot_a or any eMMC partition! Always test the
# resulting image with `fastboot boot` first.
#
# Usage:
#   scripts/update_kernel_73.sh --check          # check kernel.org only
#   scripts/update_kernel_73.sh [--no-build]     # fetch + rebase (+ build)
#   scripts/update_kernel_73.sh --target v7.3.12 # pin a specific 7.3.y tag
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
GIT_DIR_SRC="$REPO_ROOT/linux"
WT="$REPO_ROOT/linux-7.3"
BUILD="$REPO_ROOT/build-7.3"
CONFIG_SEED="$REPO_ROOT/configs/c69-7.3.config"
INITRAMFS="$REPO_ROOT/out/initramfs.cpio.gz"
CHECK_ONLY=0
DO_BUILD=1
TARGET_TAG=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --check) CHECK_ONLY=1; shift ;;
        --no-build) DO_BUILD=0; shift ;;
        --target) TARGET_TAG="$2"; shift 2 ;;
        -h|--help) sed -n '2,14p' "$0"; exit 0 ;;
        *) echo "Unknown option: $1" >&2; exit 1 ;;
    esac
done

if [[ ! -d "$WT" ]]; then
    echo "ERROR: worktree not found: $WT" >&2
    exit 1
fi

CUR_BASE="$(git -C "$WT" describe --tags --abbrev=0 --match 'v7.3*' 2>/dev/null || true)"
CUR_HEAD="$(git -C "$WT" rev-parse --short HEAD)"
echo "==> Current c69-7.3 base: ${CUR_BASE:-unknown} (HEAD $CUR_HEAD)"

if [[ -z "$TARGET_TAG" ]]; then
    echo "==> Checking kernel.org/releases.json for latest 7.3.y..."
    LATEST_VER="$(python3 - <<'PY'
import json, urllib.request
data = json.load(urllib.request.urlopen("https://www.kernel.org/releases.json", timeout=15))
found = []
for r in data.get("releases", []):
    v = r.get("version", "")
    if v == "7.3" or v.startswith("7.3."):
        found.append((r.get("moniker", ""), v, r.get("released", {}).get("isodate", ""), r.get("iseol", False)))
if not found:
    raise SystemExit("ERROR: no 7.3.y release found in releases.json")
for m, v, d, eol in found:
    print(f"    {m}: {v} (released {d}, eol={eol})", flush=True)
# Pick highest numeric 7.3.y
def key(item):
    parts = item[1].split(".")
    return tuple(int(x) for x in parts)
print("LATEST=" + max(found, key=key)[1])
PY
)"
    LATEST_LINE="$(echo "$LATEST_VER" | grep '^LATEST=' | tail -n1)"
    echo "$LATEST_VER" | grep -v '^LATEST='
    TARGET_TAG="v${LATEST_LINE#LATEST=}"
fi

echo "==> Target tag: $TARGET_TAG"

if [[ "$CHECK_ONLY" -eq 1 ]]; then
    if [[ "$CUR_BASE" == "$TARGET_TAG" ]]; then
        echo "==> Already up to date on $TARGET_TAG."
    else
        echo "==> Update available: ${CUR_BASE:-unknown} -> $TARGET_TAG"
    fi
    exit 0
fi

# Refuse to rebase a dirty worktree
if [[ -n "$(git -C "$WT" status --porcelain)" ]]; then
    echo "ERROR: $WT has uncommitted changes. Commit or clean first." >&2
    exit 1
fi

if [[ "$CUR_BASE" == "$TARGET_TAG" ]]; then
    echo "==> Already rebased onto $TARGET_TAG — rebuilding only if requested."
else
    echo "==> Fetching $TARGET_TAG (shallow)..."
    git -C "$GIT_DIR_SRC" fetch --depth=1 origin "tag" "$TARGET_TAG"

    BACKUP_BR="c69-7.3-prev-${CUR_BASE:-head}-${CUR_HEAD}"
    echo "==> Saving backup branch: $BACKUP_BR"
    git -C "$WT" branch -f "$BACKUP_BR" HEAD

    echo "==> Rebasing c69-7.3 (${CUR_BASE}..HEAD) onto $TARGET_TAG..."
    if ! git -C "$WT" rebase --onto "$TARGET_TAG" "$CUR_BASE" c69-7.3; then
        echo "" >&2
        echo "REBASE CONFLICT! Resolve inside $WT, or abort with:" >&2
        echo "  git -C $WT rebase --abort" >&2
        echo "Backup branch preserved at: $BACKUP_BR" >&2
        exit 2
    fi
    echo "==> Rebase OK! Commits on top of $TARGET_TAG:"
    git -C "$WT" log --oneline "${TARGET_TAG}..HEAD"
fi

if [[ "$DO_BUILD" -eq 0 ]]; then
    echo "==> --no-build specified; stopping before compile."
    exit 0
fi

if [[ ! -f "$BUILD/.config" ]]; then
    if [[ -f "$CONFIG_SEED" ]]; then
        mkdir -p "$BUILD"
        cp "$CONFIG_SEED" "$BUILD/.config"
    else
        echo "ERROR: no $BUILD/.config and no $CONFIG_SEED" >&2
        exit 1
    fi
fi

OUT_IMG="$REPO_ROOT/out/c69-mainline-shim-${TARGET_TAG#v}-test.img"
echo "==> Building RAM-test image: $OUT_IMG"
"$REPO_ROOT/scripts/build_kernel.sh" \
    --src "$WT" \
    --out "$BUILD" \
    --initramfs "$INITRAMFS" \
    --output "$OUT_IMG"

echo ""
echo "================ UPDATE REPORT ================"
echo "  Previous base : ${CUR_BASE:-unknown} ($CUR_HEAD)"
echo "  New base      : $TARGET_TAG ($(git -C "$WT" rev-parse --short HEAD))"
echo "  Boot image    : $OUT_IMG"
echo "  SHA-256       : $(sha256sum "$OUT_IMG" | awk '{print $1}')"
echo "  RAM test cmd  : fastboot boot $OUT_IMG"
echo "  NOTE          : This script NEVER flashes boot_a!"
echo "==============================================="
