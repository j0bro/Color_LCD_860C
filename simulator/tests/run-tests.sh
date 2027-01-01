#!/bin/sh
# Headless smoke test of the 860C UI simulator.
# usage: tests/run-tests.sh <sim860c-headless> <output-dir>
set -u
BIN=$1
OUT=$2
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$OUT"
BIN=$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")
OUT=$(cd "$OUT" && pwd)
FLASH=$OUT/flash.bin
rm -f "$FLASH" "$OUT"/*.png
fail=0

run() { # name expected-exit args...
  name=$1
  want=$2
  shift 2
  (cd "$OUT" && "$BIN" "$@") >"$OUT/$name.log" 2>&1
  got=$?
  if [ "$got" -eq "$want" ]; then
    echo "PASS $name"
  else
    echo "FAIL $name (exit $got, expected $want)"
    sed 's/^/    /' "$OUT/$name.log"
    fail=1
  fi
}

run boot 0 --fresh --rtc 10:00 "$HERE/scripts/01-boot.sim"
run ride 0 --fresh --rtc 10:00 --flash "$FLASH" "$HERE/scripts/02-ride.sim"
run persist 0 --flash "$FLASH" "$HERE/scripts/03-persist.sim"
run version 0 --rtc 10:00 "$HERE/scripts/04-version.sim"
run link-off 0 --rtc 10:00 "$HERE/scripts/05-link-off.sim"
run boot-held 0 --rtc 10:00 "$HERE/scripts/06-boot-held.sim"
run config 0 --rtc 10:00 "$HERE/scripts/07-config.sim"
run bad-command 2 -c "wait 10; no-such-command"
run failed-expect 1 -c "wait 3000; expect screen config"

# Deterministic output: the same script gives the same screenshot.
mkdir -p "$OUT/repeat"
(cd "$OUT/repeat" && "$BIN" --rtc 10:00 "$HERE/scripts/01-boot.sim") >/dev/null 2>&1
if cmp -s "$OUT/main.png" "$OUT/repeat/main.png"; then
  echo "PASS deterministic"
else
  echo "FAIL deterministic (main.png differs between runs)"
  fail=1
fi

for png in boot main ride error-e05 off second-boot wrong-version link-off boot-held config config-battery; do
  if ! head -c 8 "$OUT/$png.png" 2>/dev/null | od -An -tx1 | tr -s " " | grep -q "89 50 4e 47 0d 0a 1a 0a"; then
    echo "FAIL screenshot $png.png missing or not a PNG"
    fail=1
  fi
done

# Sanitizer builds: list each firmware finding once.
findings=$(cat "$OUT"/*.log | grep -E "runtime error:|ERROR: AddressSanitizer" | sed -E 's/==[0-9]+==//; s/ on address 0x[0-9a-f]+.*//' | sort -u)
if [ -n "$findings" ]; then
  echo "sanitizer findings:"
  echo "$findings" | sed 's/^/    /'
fi

[ "$fail" -eq 0 ] && echo "all simulator tests passed"
exit "$fail"
