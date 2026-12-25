#!/bin/bash
set -euo pipefail

if [[ $# != 2 ]]; then
    echo "Usage: bash $0 'Developer ID Application: Company Name (TEAMID)' notary-keychain-profile" >&2
    exit 2
fi

script_dir=$(cd "$(dirname "$0")" && pwd)
output_dir="$script_dir/output"
app="$output_dir/Example Setup.app"
dmg="$output_dir/ExampleSetup.dmg"
identity=$1
profile=$2
[[ -d "$app/Contents/Resources/InstallerPayload" && ! -e "$dmg" ]] || {
    echo "Build Example Setup.app first and choose a fresh output directory for the release." >&2
    exit 1
}

work=$(mktemp -d "$output_dir/.example-release.XXXXXXXX")
trap '/bin/rm -rf "$work"' EXIT
mkdir "$work/image"
staged_app="$work/image/Example Setup.app"
staged_dmg="$work/ExampleSetup.dmg"

ditto "$app" "$staged_app"
codesign --force --options runtime --timestamp --sign "$identity" "$staged_app"/Contents/Helpers/*.app
codesign --force --options runtime --timestamp --sign "$identity" "$staged_app"
codesign --verify --deep --strict "$staged_app"
hdiutil create -quiet -format UDZO -volname "Example Setup" -srcfolder "$work/image" "$staged_dmg"
codesign --force --timestamp --sign "$identity" "$staged_dmg"
codesign --verify "$staged_dmg"
xcrun notarytool submit "$staged_dmg" --keychain-profile "$profile" --wait
xcrun stapler staple "$staged_dmg"
xcrun stapler validate "$staged_dmg"
mv -n "$staged_dmg" "$dmg"
test ! -e "$staged_dmg"
echo "Created $dmg"
