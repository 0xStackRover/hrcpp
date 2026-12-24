#!/bin/sh
# usage: cli_test.sh path/to/hrcpp
set -eu
hrcpp=$(realpath "$1")
dir=$(mktemp -d)
pid=
trap 'test -z "$pid" || kill "$pid" 2>/dev/null || true; rm -rf "$dir"' EXIT
cd "$dir"
mkdir src
echo one > src/a.cpp
"$hrcpp" -w src -b 'grep -v broken src/a.cpp > out' -- sh -c 'cat out >> runs; exec sleep 30' 2> log &
pid=$!

wait_for() { # $1: expected contents of runs
    i=0
    while [ "$(cat runs 2>/dev/null | tr '\n' ' ')" != "$1" ]; do
        i=$((i + 1))
        [ $i -lt 100 ] || { echo "FAILED: wanted '$1'"; cat runs log; exit 1; }
        sleep 0.1
    done
}
wait_for "one "
echo two > src/a.cpp
wait_for "one two "
echo broken > src/a.cpp # build fails, the old program keeps running
sleep 1
echo three > src/a.cpp
wait_for "one two three "
kill "$pid"
wait "$pid"
pid=
echo OK
