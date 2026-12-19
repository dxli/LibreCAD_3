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
import hashlib, pathlib, time, urllib.error, urllib.request, sys
root = pathlib.Path(sys.argv[1])
tools = (
    ('linuxdeploy-x86_64.AppImage', 'linuxdeploy/linuxdeploy', '817816807',
     '36afdc02a991409fc418c110ecc23b1d0e89b792b437551d64a165c585efb0a1'),
    ('linuxdeploy-plugin-qt-x86_64.AppImage', 'linuxdeploy/linuxdeploy-plugin-qt', '525032210',
     'cfc1055b2b9dbc08412b579f20990b7b41a17b61beaa5847dc9477c96c9e9617'),
    ('runtime-x86_64', 'AppImage/type2-runtime', '657374641',
     '617aa77314d57c8b8e4fae9c3f0b35af7b30d5529cb69e98f64f92510ed98a46'),
)
for name, repo, asset, expected in tools:
    path = root/name
    for attempt in range(3):
        # Release URLs avoid the API's unauthenticated rate limit; the asset
        # endpoint can still retrieve the pinned binary if continuous moves.
        tag = 'continuous'
        url = (f'https://github.com/{repo}/releases/download/{tag}/{name}' if attempt != 1 else
               f'https://api.github.com/repos/{repo}/releases/assets/{asset}')
        request = urllib.request.Request(url + '?download=1&attempt=' + str(attempt),
            headers={'Accept': 'application/octet-stream', 'User-Agent': 'LibreCAD-renderer-CI',
                     'X-GitHub-Api-Version': '2022-11-28', 'Cache-Control': 'no-cache'})
        try:
            digest = hashlib.sha256()
            with urllib.request.urlopen(request, timeout=60) as response, path.open('wb') as out:
                for chunk in iter(lambda: response.read(1024*1024), b''):
                    digest.update(chunk)
                    out.write(chunk)
            if digest.hexdigest() == expected:
                break
            print(f'{name}: digest mismatch ({digest.hexdigest()})', file=sys.stderr)
        except (OSError, urllib.error.URLError) as error:
            print(f'{name}: download attempt {attempt + 1} failed: {error}', file=sys.stderr)
        path.unlink(missing_ok=True)
        if attempt < 2:
            time.sleep(attempt + 1)
    else:
        raise SystemExit('Deployment tool download or digest failed: ' + name)
    (root/name).chmod(0o755)
PY
ln -s linuxdeploy-plugin-qt-x86_64.AppImage "$output/tools/linuxdeploy-plugin-qt"
repo=$(cd "$script_dir/../.." && pwd -P)
cp "$repo/desktop/librecad.png" "$output/AppDir/librecad.png"
cp "$repo/desktop/librecad.desktop" "$output/AppDir/librecad.desktop"
export APPIMAGE_EXTRACT_AND_RUN=1
export PATH="$output/tools:$PATH"
export LDAI_VERSION="$revision"
export LDAI_RUNTIME_FILE="$output/tools/runtime-x86_64"
export LDAI_OUTPUT="$output/LibreCAD-$revision-x86_64.AppImage"
export QMAKE=${QMAKE:-/usr/bin/qmake6}
"$output/tools/linuxdeploy-x86_64.AppImage" --appdir "$output/AppDir" \
    --executable "$output/AppDir/usr/bin/librecad" \
    --desktop-file "$output/AppDir/librecad.desktop" \
    --icon-file "$output/AppDir/librecad.png" --plugin qt \
    --custom-apprun "$script_dir/AppRun"
# Produce the final image with the same pinned tool and deployed tree.
(
    cd "$output"
    "$output/tools/linuxdeploy-x86_64.AppImage" --appdir "$output/AppDir" --output appimage
)
[[ -s "$LDAI_OUTPUT" && -x "$LDAI_OUTPUT" ]]
