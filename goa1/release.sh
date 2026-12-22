#!/bin/sh
# Builds GOA-1's package for a release, alone in goa1/build/release/ (goa1/build/ also holds the committed dev build):
#   goa1/release.sh X.Y     goa1-X.Y.fwsc
#   goa1/release.sh         goa1.fwsc, a development build (the release workflow's trial run)
# .github/workflows/release.yml runs it on GitHub, where bsp/ is not checked out yet.
set -eu
cd "$(dirname "$0")/.."
[ -e bsp/loader ] || git submodule update --init --depth 1 bsp
PY=.venv/bin/python
[ -x "$PY" ] || PY=python3
rm -rf goa1/build/release
if [ $# -gt 0 ]; then
    "$PY" tools/build.py goa1 --release "$1"
    package=goa1-$1.fwsc
else
    "$PY" tools/build.py goa1
    package=goa1.fwsc
fi
mkdir -p goa1/build/release
cp "goa1/build/$package" goa1/build/release/
echo "release: goa1/build/release/$package"
