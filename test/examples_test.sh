#!/bin/sh
# Runs every example on a copy, edits it, and checks the change arrives. Also installs from a tarball.
set -eu
repo=$(cd "$(dirname "$0")/.." && pwd)
dir=$(mktemp -d)
export TMPDIR="$dir" # killed hosts leave their build folders there
group=
cleanup() {
    test -z "$group" || kill -TERM "-$group" 2>/dev/null || true
    test ! -x "$dir/prefix/bin/hrcpp" || { cd "$dir/examples/daemon" 2>/dev/null && "$dir/prefix/bin/hrcpp" stop >/dev/null 2>&1; } || true
    rm -rf "$dir"
}
trap cleanup EXIT
cp -r "$repo/examples" "$repo/include" "$dir/"

wait_for() { # $1: pattern, $2: file
    i=0
    until grep -q "$1" "$2" 2>/dev/null; do
        i=$((i + 1))
        [ $i -lt 600 ] || { echo "FAILED: no '$1' in $2"; cat "$2"; exit 1; }
        sleep 0.1
    done
}
run() { # start in its own process group, output to out.log
    setsid "$@" > out.log 2>&1 < /dev/null &
    group=$!
}
stop() {
    kill -TERM "-$group" 2>/dev/null || true
    wait "$group" 2>/dev/null || true
    group=
}

examples="library engine"
[ "$(uname -m)" != x86_64 ] || examples="$examples patching"
for name in $examples; do
    cd "$dir/examples/$name"
    c++ -std=c++17 -I../../include main.cpp -o host -pthread -ldl
    run ./host
    wait_for "frame 2" out.log
    sed -i 's/"frame %d/"edited %d/' game/game.cpp
    wait_for "edited" out.log
    if [ $name = patching ]; then # the score carried on instead of restarting at 1
        [ "$(grep -m1 edited out.log | awk '{print $4}')" -gt 2 ] || { echo "FAILED: global reset"; cat out.log; exit 1; }
    fi
    stop
    echo "ok $name"
done

cd "$dir/examples/cmake"
cmake -S . -B build -DFETCHCONTENT_SOURCE_DIR_HRCPP="$repo" > /dev/null
run cmake --build build --target watch
wait_for "^hello" out.log
sed -i 's/"hello"/"edited"/' src/main.cpp
wait_for "^edited" out.log
stop
echo "ok cmake"

# install.sh as "curl | sh", from a tarball laid out like GitHub's
cd "$repo"
tar -czf "$dir/hrcpp.tar.gz" --transform 's,^\.,hrcpp-master,' --exclude=./.git --exclude='./build*' .
cd "$dir"
CXX="env c++" HRCPP_URL="file://$dir/hrcpp.tar.gz" sh -s -- "$dir/prefix" < "$repo/install.sh" > /dev/null
PKG_CONFIG_PATH="$dir/prefix/share/pkgconfig" sh -c \
    'c++ -std=c++11 examples/library/main.cpp $(pkg-config --cflags --libs hrcpp) -o pc_host'
mkdir consumer
cp examples/library/main.cpp consumer/
printf 'cmake_minimum_required(VERSION 3.16)\nproject(c CXX)\nfind_package(hrcpp REQUIRED)\nadd_executable(c main.cpp)\ntarget_link_libraries(c PRIVATE hrcpp::hrcpp)\n' > consumer/CMakeLists.txt
cmake -S consumer -B consumer/build -DCMAKE_PREFIX_PATH="$dir/prefix" > /dev/null
cmake --build consumer/build > /dev/null
echo "ok install"

if command -v rustc > /dev/null; then
    cd "$dir/examples/rust"
    c++ -std=c++17 -I../../include main.cpp -o host -pthread -ldl
    run ./host
    wait_for "frame 2" out.log
    sed -i 's/"frame {}/"edited {}/' game.rs
    wait_for "edited" out.log
    [ "$(grep -m1 edited out.log | awk '{print $2}')" -gt 2 ] || { echo "FAILED: the count reset"; cat out.log; exit 1; }
    stop
    echo "ok rust module"
fi

if [ "$(uname -m)" = x86_64 ]; then
    cd "$dir/examples/make"
    run "$dir/prefix/bin/hrcpp"
    wait_for "^frame 2 score 20" out.log
    sed -i 's/frame \* 10/frame * 1000 + 7/' game.cpp
    wait_for "score [0-9]*007$" out.log
    wait_for "patched" out.log
    stop
    echo "ok make"
fi

cd "$dir/examples/daemon"
"$dir/prefix/bin/hrcpp" -d > /dev/null
wait_for "^hello" .hrcpp.log
sed -i 's/"hello"/"edited"/' main.cpp
wait_for "^edited" .hrcpp.log
"$dir/prefix/bin/hrcpp" stop
echo "ok daemon"
