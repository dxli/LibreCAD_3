#!/usr/bin/env bash
set -euo pipefail
if [[ $# -ne 2 ]]; then
    echo "Usage: $0 <installed-prefix> <new-project-directory>" >&2
    exit 2
fi
prefix=$(cd "$1" && pwd -P)
project=$2
[[ ! -e "$project" ]]
script_dir=$(cd "$(dirname "$0")" && pwd -P)
mkdir -p "$project/payload/usr"
cp -a "$prefix/." "$project/payload/usr/"
cp "$script_dir/renderer-snap/snapcraft.yaml" "$project/snapcraft.yaml"
cd "$project"
# The matching core26 runner builds directly on the host.
sudo env PATH="$PATH:/snap/bin" snapcraft pack --destructive-mode
shopt -s nullglob
packages=(*.snap)
[[ ${#packages[@]} -eq 1 ]]
