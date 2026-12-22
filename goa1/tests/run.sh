#!/bin/sh
# Builds the simulator and runs GOA-1's scripts (goa1/tests/*.txt) in it, all at once. Screenshots, sound files and
# logs go to goa1/build/test/NAME/.
set -eu
cd "$(dirname "$0")/../.."
PY=.venv/bin/python
[ -x "$PY" ] || PY=python3
"$PY" tools/build.py goa1 --host
rm -rf goa1/build/test
for t in goa1/tests/*.txt; do
    out=goa1/build/test/$(basename "$t" .txt)
    mkdir -p "$out"
    ( if goa1/build/host/goa1_host "$t" "$out" >"$out/log.txt" 2>&1; then echo ok; else echo FAILED; fi >"$out/result" ) &
done
wait
bad=0
for t in goa1/tests/*.txt; do
    out=goa1/build/test/$(basename "$t" .txt)
    echo "$(cat "$out/result")  $t"
    [ "$(cat "$out/result")" = ok ] || { bad=1; tail -20 "$out/log.txt"; }
done
exit $bad
