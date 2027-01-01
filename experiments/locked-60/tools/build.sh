#!/usr/bin/env bash
# NAME  build the trial and keep a copy of it under that name
set -uo pipefail
cd "$(git rev-parse --show-toplevel)"
base=build/experiments/locked-60
# a failed build must not leave an older copy to be run by mistake
rm -f "$base/$1"/starfox64.psp.{prx,elf}
if ! nice bash experiments/locked-60/build.sh "$base/trial" > "$base/trial.log" 2>&1; then
    tail -30 "$base/trial.log"
    echo "build failed"
    exit 1
fi
mkdir -p "$base/$1"
cp "$base"/trial/*.prx "$base"/trial/*.elf "$base/$1/"
echo "built $base/$1"
