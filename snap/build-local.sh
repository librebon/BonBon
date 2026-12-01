#!/bin/bash
# Build the snap from this checkout. Snapcraft has no --project-file flag,
# so this briefly puts snapcraft-local.yaml in place as snap/snapcraft.yaml
# and restores the official recipe afterwards.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
official="$root/snap/snapcraft.yaml"
local="$root/snap/snapcraft-local.yaml"
backup="$root/snap/snapcraft.yaml.official"
if [ ! -f "$local" ]; then
  echo "missing $local" >&2
  exit 1
fi
if [ -e "$backup" ]; then
  echo "refusing to overwrite $backup" >&2
  exit 1
fi
cp -a "$official" "$backup"
cleanup() { mv -f "$backup" "$official"; }
trap cleanup EXIT
cp -a "$local" "$official"
exec snapcraft pack "$@"
