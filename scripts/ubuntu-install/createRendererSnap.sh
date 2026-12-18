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
# Snapcraft's confined APT index may differ from the host's signed Ubuntu
# index. Download the complete runtime closure with the host's APT instead.
cache="$project/apt-archives"
mkdir -p "$cache/partial"
mapfile -t packages < "$script_dir/renderer-snap/runtime-packages.txt"
apt-get -y --download-only --no-install-recommends \
    -o Debug::NoLocking=1 -o Dir::State::status=/dev/null \
    -o "Dir::Cache::archives=$cache" install "${packages[@]}"
shopt -s nullglob
archives=("$cache"/*.deb)
[[ ${#archives[@]} -gt 0 ]]
for archive in "${archives[@]}"; do
    # core26 supplies its own C runtime and dynamic loader.
    case "$(dpkg-deb -f "$archive" Package)" in libc6|libc-bin) continue ;; esac
    dpkg-deb -x "$archive" "$project/payload"
done
rm -rf "$cache" "$project/payload/etc" "$project/payload/var"
cd "$project"
# The matching core26 runner builds directly on the host.
sudo env PATH="$PATH:/snap/bin" snapcraft pack --destructive-mode
packages=(*.snap)
[[ ${#packages[@]} -eq 1 ]]
