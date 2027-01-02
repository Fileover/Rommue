#!/bin/sh
# Builds dist/Rommue.app (window), dist/rommue-cli and dist/Rommue-macos.zip on macOS.
# Needs Blood 0.0.30 (pinned in workspace.blood) and Xcode Command Line Tools 16.3 or newer.
#
#   ./build-macos.sh               Apple Silicon build
#   ./build-macos.sh --universal   Apple Silicon + Intel (Intel is cross-compiled and untested)
#
# Environment:
#   ROMMUE_BUNDLE_ID   bundle identifier (default: io.github.rommue)
#   CODESIGN_IDENTITY  signing identity, e.g. "Developer ID Application: Name (TEAMID)";
#                      default "-" signs ad hoc, which runs on the machine that built it
set -eu

cd "$(dirname "$0")"

universal=0
for arg in "$@"; do
    case "$arg" in
        --universal) universal=1 ;;
        -h|--help) sed -n '2,12p' "$0"; exit 0 ;;
        *) echo "build-macos.sh: unknown option $arg" >&2; exit 2 ;;
    esac
done

[ "$(uname -s)" = Darwin ] || { echo "build-macos.sh: run this on macOS" >&2; exit 1; }
command -v blood >/dev/null 2>&1 || { echo "build-macos.sh: Blood was not found on PATH. See README.md." >&2; exit 1; }

bundle_id="${ROMMUE_BUNDLE_ID:-io.github.rommue}"
identity="${CODESIGN_IDENTITY:--}"
version="$(sed -n 's/^pub const APP_VERSION: str = "\(.*\)"$/\1/p' app/dialogs.blood)"
[ -n "$version" ] || { echo "build-macos.sh: APP_VERSION not found in app/dialogs.blood" >&2; exit 1; }

mkdir -p dist
build=dist/.macos-build
rm -rf "$build"
mkdir -p "$build"

blood build gui.main -o "$build/rommue-arm64"
blood build romcli.main -o "$build/rommue-cli-arm64"
if [ "$universal" -eq 1 ]; then
    blood build gui.main --target macos-x64 -o "$build/rommue-x64"
    blood build romcli.main --target macos-x64 -o "$build/rommue-cli-x64"
    lipo -create "$build/rommue-arm64" "$build/rommue-x64" -output "$build/rommue"
    lipo -create "$build/rommue-cli-arm64" "$build/rommue-cli-x64" -output "$build/rommue-cli"
else
    cp "$build/rommue-arm64" "$build/rommue"
    cp "$build/rommue-cli-arm64" "$build/rommue-cli"
fi

app=dist/Rommue.app
rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
cp "$build/rommue" "$app/Contents/MacOS/rommue"
cp assets/rommue.icns "$app/Contents/Resources/rommue.icns"
sed -e "s/@VERSION@/$version/g" -e "s/@BUNDLE_ID@/$bundle_id/g" packaging/macos/Info.plist > "$app/Contents/Info.plist"
printf 'APPL????' > "$app/Contents/PkgInfo"
plutil -lint "$app/Contents/Info.plist" >/dev/null
cp "$build/rommue-cli" dist/rommue-cli

if [ "$identity" = "-" ]; then
    codesign --force --sign - "$app"
    codesign --force --sign - dist/rommue-cli
else
    codesign --force --options runtime --timestamp --sign "$identity" "$app"
    codesign --force --options runtime --timestamp --sign "$identity" dist/rommue-cli
fi
codesign --verify --strict "$app"

rm -f dist/Rommue-macos.zip
ditto -c -k --keepParent "$app" dist/Rommue-macos.zip
rm -rf "$build"

echo "Done: $app ($(lipo -archs "$app/Contents/MacOS/rommue")), dist/rommue-cli and dist/Rommue-macos.zip"
