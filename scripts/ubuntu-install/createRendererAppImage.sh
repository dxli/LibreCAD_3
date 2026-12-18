#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ne 3 ]]; then
    echo "Usage: $0 <installed-prefix> <new-output-directory> <revision>" >&2
    exit 2
fi
prefix=$(cd "$1" && pwd -P)
output=$2
revision=$3
[[ "$revision" =~ ^[0-9a-f]{40}$ ]]
[[ ! -e "$output" ]]
script_dir=$(cd "$(dirname "$0")" && pwd -P)
mkdir -p "$output/tools" "$output/AppDir/usr"
output=$(cd "$output" && pwd -P)
cp -a "$prefix/." "$output/AppDir/usr/"
# Release asset IDs and digests pin the exact deployment tools.
python3 -B - "$output/tools" <<'PY'
import hashlib, pathlib, urllib.request, sys
root = pathlib.Path(sys.argv[1])
tools = (
    ('linuxdeploy-x86_64.AppImage', 'https://api.github.com/repos/linuxdeploy/linuxdeploy/releases/assets/817816807',
     '36afdc02a991409fc418c110ecc23b1d0e89b792b437551d64a165c585efb0a1'),
    ('linuxdeploy-plugin-qt-x86_64.AppImage', 'https://api.github.com/repos/linuxdeploy/linuxdeploy-plugin-qt/releases/assets/525032210',
     'cfc1055b2b9dbc08412b579f2090b7b41a17b61beaa5847dc9477c96c9e9617'),
)
for name, url, expected in tools:
    request = urllib.request.Request(url, headers={'Accept': 'application/octet-stream', 'User-Agent': 'LibreCAD-renderer-CI'})
    with urllib.request.urlopen(request, timeout=120) as response, (root/name).open('xb') as out:
        digest = hashlib.sha256()
        for chunk in iter(lambda: response.read(1024*1024), b''):
            digest.update(chunk)
            out.write(chunk)
    if digest.hexdigest() != expected:
        raise SystemExit('Deployment tool digest mismatch: ' + name)
    (root/name).chmod(0o755)
PY
ln -s linuxdeploy-plugin-qt-x86_64.AppImage "$output/tools/linuxdeploy-plugin-qt"
repo=$(cd "$script_dir/../.." && pwd -P)
cp "$repo/lcUI/ui/icons/librecad.svg" "$output/AppDir/librecad.svg"
cp "$repo/desktop/librecad.desktop" "$output/AppDir/librecad.desktop"
export APPIMAGE_EXTRACT_AND_RUN=1
export PATH="$output/tools:$PATH"
export VERSION="$revision"
export QMAKE=${QMAKE:-/usr/bin/qmake6}
"$output/tools/linuxdeploy-x86_64.AppImage" --appdir "$output/AppDir" \
    --executable "$output/AppDir/usr/bin/librecad" \
    --desktop-file "$output/AppDir/librecad.desktop" \
    --icon-file "$output/AppDir/librecad.svg" --plugin qt \
    --custom-apprun "$script_dir/AppRun"
# Produce the final image with the same pinned tool and deployed tree.
(
    cd "$output"
    "$output/tools/linuxdeploy-x86_64.AppImage" --appdir "$output/AppDir" --output appimage
)
shopt -s nullglob
images=("$output"/*.AppImage)
[[ ${#images[@]} -eq 1 ]]
mv "${images[0]}" "$output/LibreCAD-$revision-x86_64.AppImage"
