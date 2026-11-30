#!/bin/sh
# Builds FrequenSee.pkg from the built plugins.
#
#   packaging/macos/build-pkg.sh <dir containing FrequenSee.vst3 and FrequenSee.component> <output.pkg> [version]
#
# Files put in place by the macOS installer carry no quarantine flag, which is
# what stops downloaded, unnotarised plugins from loading. The bundles are
# signed ad hoc first, which Apple Silicon requires for any code to run.
set -eu

src=$1
out=$2
version=${3:-1.0.0}
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

mkdir -p "$work/root/Library/Audio/Plug-Ins/VST3" "$work/root/Library/Audio/Plug-Ins/Components"
ditto "$src/FrequenSee.vst3" "$work/root/Library/Audio/Plug-Ins/VST3/FrequenSee.vst3"
ditto "$src/FrequenSee.component" "$work/root/Library/Audio/Plug-Ins/Components/FrequenSee.component"

for bundle in "$work/root/Library/Audio/Plug-Ins/VST3/FrequenSee.vst3" \
              "$work/root/Library/Audio/Plug-Ins/Components/FrequenSee.component"; do
    xattr -cr "$bundle"
    codesign --force --deep --sign - "$bundle"
    codesign --verify --deep --strict "$bundle"
done

# Without this, Installer "relocates" a bundle to wherever it finds an older
# copy with the same identifier instead of installing it where it belongs.
pkgbuild --analyze --root "$work/root" "$work/components.plist"
i=0
while plutil -extract "$i" xml1 -o /dev/null "$work/components.plist" >/dev/null 2>&1; do
    plutil -replace "$i.BundleIsRelocatable" -bool NO "$work/components.plist"
    i=$((i + 1))
done
[ "$i" -gt 0 ] || { echo "no bundles found in the package root" >&2; exit 1; }

pkgbuild --root "$work/root" \
         --component-plist "$work/components.plist" \
         --scripts "$here/scripts" \
         --identifier com.enkiclaude.frequensee \
         --version "$version" \
         --install-location / \
         "$out"

echo "built $out"
