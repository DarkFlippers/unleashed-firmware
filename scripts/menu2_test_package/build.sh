#!/usr/bin/env bash
set -euo pipefail

if [[ $# != 2 ]]; then
    printf 'Usage: %s <official-flipper-z-f7-update-1688.tgz> <output-directory>\n' "$0" >&2
    exit 2
fi
stock="$(realpath "$1")"
out="$(realpath -m "$2")"
base=9d2de5d5321d67e385a7bef7e71e46d230bc8c8d
stock_sha=dda03e8027bc4685d8d97729e582e79b918ea23dc66efa673e045ea9ba55c716
here="$(cd "$(dirname "$0")" && pwd -P)"
repo="$(git -C "$here" rev-parse --show-toplevel)"
[[ "$(sha256sum "$stock" | cut -d' ' -f1)" == "$stock_sha" ]] || { echo 'Expected the original stock F7 dev 1688 TGZ.' >&2; exit 1; }
mkdir -p "$out/switch-src"
work="$out/firmware"
if [[ -e "$work" ]]; then echo "Output worktree already exists: $work" >&2; exit 1; fi

git -C "$repo" worktree add --detach "$work" "$base"
git -C "$repo" diff --binary "$base" HEAD -- . \
    ':!scripts/menu2_test_package' ':!applications_user/menu_switch_1688' | git -C "$work" apply --binary
git -C "$work" submodule update --init --recursive
cp "$stock" "$out/flipper-z-f7-update-1688-stock.tgz"
cp "$repo"/applications_user/menu_switch_1688/{application.fam,menu_switch.c,package_check.c,package_check.h} "$out/switch-src/"
export FBT_NO_SYNC=1 FORCE_NO_DIRTY=yes WORKFLOW_BRANCH_OR_TAG=m2-local DIST_SUFFIX=1688-m2s
cd "$work"
./fbt -j2 TARGET_HW=7 COMPACT=1 DEBUG=0 firmware_dfu fap_main_menu_settings get_apiversion
FBT_TOOLCHAIN_PATH="${FBT_TOOLCHAIN_PATH:-$work}"
# Load the same Python environment and firmware scripts as fbt.
SCRIPT_PATH="$work"
FBT_VERBOSE="${FBT_VERBOSE:-}"
source "$work/scripts/toolchain/fbtenv.sh"
export PYTHONPATH="$work/scripts${PYTHONPATH:+:$PYTHONPATH}"
python3 "$here/assemble.py" stage "$work" "$out"
mkdir -p applications_user/menu_switch_1688
cp "$out"/switch-src/* applications_user/menu_switch_1688/
./fbt -j2 TARGET_HW=7 COMPACT=1 DEBUG=0 fap_menu_switch_1688
python3 "$here/assemble.py" finish "$work" "$out"
