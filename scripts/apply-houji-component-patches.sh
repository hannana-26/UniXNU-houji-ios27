#!/usr/bin/env bash
# Apply houji's component patches (patches/components/<Component>/*.patch) to the component checkouts of a UniXNU tree.
#
#   scripts/apply-houji-component-patches.sh UNIXNU_ROOT
#
# For the CI pre_build step (macos.yml runs it in the UniXNU checkout before `./unixnu build kernel`):
#   bash "$DEVICE_DIR/scripts/apply-houji-component-patches.sh" "$PWD"
# Each component is a submodule at drivers/<Component>; an empty one is checked out first. A patch already in place is skipped,
# so the script can run again. A patched submodule has local changes, and `unixnu` then leaves its checkout alone
# (feeds.update_submodules), so the build uses the patched source.
set -euo pipefail
root=${1:?usage: apply-houji-component-patches.sh UNIXNU_ROOT}
root=$(cd "$root" && pwd)
here=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
patches=$here/patches/components
[ -d "$patches" ] || { echo "no $patches" >&2; exit 1; }
[ -f "$root/components.toml" ] || { echo "$root is not a UniXNU checkout (no components.toml)" >&2; exit 1; }
for directory in "$patches"/*/; do
  component=$(basename "$directory")
  target=$root/drivers/$component
  if [ ! -e "$target/.git" ]; then
    git -C "$root" submodule update --init -- "drivers/$component"
  fi
  [ -e "$target/.git" ] || { echo "drivers/$component is not a checkout" >&2; exit 1; }
  for patch in "$directory"*.patch; do
    [ -f "$patch" ] || continue
    name=$component/$(basename "$patch")
    if git -C "$target" apply --check "$patch" 2>/dev/null; then
      git -C "$target" apply "$patch"
      echo "applied $name on $(git -C "$target" rev-parse --short HEAD)"
    elif git -C "$target" apply --reverse --check "$patch" 2>/dev/null; then
      echo "already applied $name"
    else
      echo "FAIL: $name does not apply to drivers/$component at $(git -C "$target" rev-parse --short HEAD)" >&2
      exit 1
    fi
  done
done
