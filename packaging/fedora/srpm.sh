#!/bin/bash
# srpm.sh OUTDIR: Create a source package from the current commit (what is not committed is left out)
set -euo pipefail
outdir=$(realpath "$1")
cd "$(dirname "${BASH_SOURCE[0]}")/../.."
# The checkout might belong to somebody else
export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=safe.directory GIT_CONFIG_VALUE_0='*'

version=$(sed -n "s/^ *version='\(.*\)',/\1/p" setup.py)
dir=pywm-$version
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

git submodule update --init
[ -f subprojects/wlroots/meson.build ] || { echo "wlroots is missing" >&2; exit 1; }
mkdir -p "$work/$dir/subprojects/wlroots"
git archive HEAD | tar -x -C "$work/$dir"
git -C subprojects/wlroots archive HEAD | tar -x -C "$work/$dir/subprojects/wlroots"
tar -czf "$work/$dir.tar.gz" -C "$work" "$dir"
sed "s/@VERSION@/$version/" packaging/fedora/pywm.spec > "$work/pywm.spec"
rpmbuild -bs --define "_sourcedir $work" --define "_srcrpmdir $outdir" "$work/pywm.spec"
