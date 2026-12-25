#!/bin/sh
# usage: cli_test.sh path/to/hrcpp
set -eu
hrcpp=$(realpath "$1")
dir=$(mktemp -d)
pid=
trap 'test -z "$pid" || kill "$pid" 2>/dev/null || true; "$hrcpp" stop >/dev/null 2>&1 || true; rm -rf "$dir"' EXIT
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

# daemon mode
rm runs
echo one > src/a.cpp
"$hrcpp" -d -w src -b 'grep -v broken src/a.cpp > out' -- sh -c 'cat out >> runs; echo $$ > program.pid; exec sleep 30' > /dev/null
wait_for "one "
if "$hrcpp" -d -w src -b true 2>/dev/null; then echo "FAILED: second daemon started"; exit 1; fi
echo two > src/a.cpp
wait_for "one two "
"$hrcpp" stop
if kill -0 "$(cat program.pid)" 2>/dev/null; then echo "FAILED: program survived stop"; exit 1; fi
if "$hrcpp" stop 2>/dev/null; then echo "FAILED: stopped twice"; exit 1; fi
grep -q building .hrcpp.log

# init and .hrcpp, another language's files, and a shell command that needs time to stop
mkdir proj && cd proj && rm -f ../runs
printf 'build = cp main.rs built\nrun = trap "echo cleaned >> ../runs; exit" TERM; cat built >> ../runs; while :; do sleep 0.1; done\n' > .hrcpp
echo one > main.rs
"$hrcpp" 2> ../log &
pid=$!
cd ..
wait_for "one "
echo two > proj/main.rs
wait_for "one cleaned two "
kill "$pid"
wait "$pid"
pid=
mkdir fresh && cd fresh
"$hrcpp" init > /dev/null
grep -q '^build = c++' .hrcpp
if "$hrcpp" init 2>/dev/null; then echo "FAILED: init overwrote"; exit 1; fi
cd ..

# arguments and .hrcpp mistakes are refused with a message
refused() { # $1: expected text, rest: arguments
    want=$1
    shift
    if "$hrcpp" "$@" > usage 2>&1; then echo "FAILED: accepted $*"; exit 1; fi
    grep -q -- "$want" usage || { echo "FAILED: no '$want' for $*"; cat usage; exit 1; }
}
"$hrcpp" --help | grep -q '^usage:'
refused usage: --nonsense
refused usage: -w
refused "cannot watch" -w no-such-directory -b true
refused "no daemon" stop
mkdir bad && cd bad
refused "nothing to set up" # nothing to set up and no .hrcpp
printf 'biuld = make\n' > .hrcpp
refused "line 1"
cd ..

# links that came with a project are never written through
mkdir links && cd links
echo precious > ../victim
ln -s ../victim .hrcpp.pid
refused "symbolic link" -d -b true
rm .hrcpp.pid
ln -sf ../victim .hrcpp.log # the refused start above left a plain one
refused "symbolic link" -d -b true
rm .hrcpp.log
ln -s ../missing .hrcpp
refused "already exists" init
cd ..
[ "$(cat victim)" = precious ] || { echo "FAILED: wrote through a link"; exit 1; }
[ ! -e missing ] || { echo "FAILED: init followed a link"; exit 1; }

# .hrcpp with Windows line endings and comments; -e without a dot; excluded and build-tree files ignored
mkdir opts opts/skip opts/out && cd opts
printf '# comment\r\n\r\nexclude = skip\r\nextension = txt\r\nbuild = echo built >> ../runs\r\n' > .hrcpp
: > out/CACHEDIR.TAG
rm -f ../runs
"$hrcpp" 2> ../log &
pid=$!
cd ..
wait_for "built "
echo x > opts/skip/a.txt
echo x > opts/out/a.txt
echo x > opts/.hidden.txt
sleep 1
wait_for "built "
echo x > opts/a.txt
wait_for "built built "
kill "$pid"
wait "$pid"
pid=

# a program that exits is reported, and started again after the next change
rm -f runs
"$hrcpp" -w src -b true -- sh -c 'echo ran >> runs' 2> log &
pid=$!
wait_for "ran "
echo four > src/a.cpp
wait_for "ran ran "
grep -q "program exited" log
kill "$pid"
wait "$pid"
pid=
echo OK
