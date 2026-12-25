#!/bin/sh
# One edit after another of a running program: none may be silently ignored, whether it is
# patched in or restarts the program. Usage: edits_test.sh HRCPP
hr=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
command -v make > /dev/null && [ "$(uname -m)" = x86_64 ] || exit 77
dir=$(mktemp -d)
group=
trap '[ -z "$group" ] || kill -TERM "-$group" 2>/dev/null; sleep 1; rm -rf "$dir"' EXIT
cd "$dir" || exit 1

cat > lib.h <<'END'
#include <functional>
#include <string>
#include <vector>
#include <map>
#include <memory>
template <class T> struct Kind { static int id() { return 1; } };
template <> struct Kind<int> { static int id() { return 1; } };
constexpr int cfun() { return 1; }
struct Inl { static const int k = 1; };
struct Widget { int a = 1; };
struct Shape { virtual ~Shape() {} virtual int first() { return 1; } };
int report(char* out, int n);
END
cat > game.cpp <<'END'
#include "lib.h"
#include <cstdio>
struct Pair { int x; int y; };
static const Pair pairValue = {1, 1};
static int (*pointer)() = nullptr;
static int one() { return 1; }
static int two() { return 2; }
static int (*const ops[])() = {one, one};
int (*hook)() = one;
std::function<int()> callback = [] { return 1; };
std::map<std::string, int> ids = {{"a", 1}};
std::vector<std::string> names = {"n1"};
const std::string label = "s1";
static std::unique_ptr<int> owned(new int(1));
char buffer[] = "b1";
int counts[4] = {1, 0, 0, 0};
double pi = 1.0;
bool flag = false;
long long big = 1;
struct Holder { Holder() : v(1) {} int v; } holder;
static int recurse(int n) { return n ? recurse(n - 1) : 1; }
static int thrower() { try { throw 1; } catch (int e) { return e; } }
static int sig(int a) { return a; }
struct Impl : Shape { int first() override { return 1; } };
int report(char* out, int n)
{
    static Impl impl;
    Shape* shape = &impl;
    Widget widget;
    return std::snprintf(out, n,
        "spec=%d cfun=%d inl=%d widget=%d pair=%d op=%d hook=%d cb=%d map=%d vec=%s str=%s own=%d buf=%s arr=%d "
        "dbl=%.0f flag=%d big=%lld holder=%d rec=%d thr=%d sig=%d virt=%d ;",
        Kind<int>::id(), cfun(), Inl::k + 0, widget.a, pairValue.y, ops[1](), hook(), callback(), ids["a"],
        names[0].c_str(), label.c_str(), *owned, buffer, counts[0], pi, flag, big, holder.v, recurse(3),
        thrower(), sig(1), shape->first());
}
END
cat > main.cpp <<'END'
#include "lib.h"
#include <cstdio>
#include <unistd.h>
int main()
{
    for (;;)
    {
        char out[2000];
        report(out, sizeof out);
        std::puts(out);
        std::fflush(stdout);
        usleep(100000);
    }
}
END
printf 'app: main.o game.o\n\t$(CXX) main.o game.o -o app\n%%.o: %%.cpp lib.h\n\t$(CXX) -std=c++14 $(CXXFLAGS) -c $< -o $@\n' > Makefile
setsid "$hr" > out.log 2>&1 < /dev/null &
group=$!

# The newest line the program printed shows the token.
seen() {
    i=0
    until grep -a '^spec=' out.log | tail -n 1 | grep -q " $1 \|^$1 "; do
        sleep 0.2
        i=$((i + 1))
        [ $i -lt 600 ] || { echo "FAILED: no $1 after the edit $2"; grep -av '^spec=' out.log | tail -20; tail -n 1 out.log; exit 1; }
    done
}

# name, file, sed expression, what the program must then print
check() {
    sleep 1.2 # so that the change has a new time, and the last one has settled
    before=$(cat "$2")
    sed -i "$3" "$2"
    [ "$before" != "$(cat "$2")" ] || { echo "FAILED: the edit $1 changed nothing"; exit 1; }
    seen "$4" "$1"
}

seen spec=1 start
check spec lib.h 's/struct Kind<int> { static int id() { return 1; } }/struct Kind<int> { static int id() { return 11; } }/' spec=11
check cfun lib.h 's/cfun() { return 1; }/cfun() { return 12; }/' cfun=12
check inclass lib.h 's/int k = 1;/int k = 13;/' inl=13
check meminit lib.h 's/int a = 1; };/int a = 14; };/' widget=14
check addmember lib.h 's/struct Widget { int a = 14; };/struct Widget { int z = 0; int a = 15; };/' widget=15
check aggregate game.cpp 's/pairValue = {1, 1}/pairValue = {1, 16}/' pair=16
check optable game.cpp 's/ops\[\])() = {one, one}/ops[])() = {one, two}/' op=2
check hook game.cpp 's/int (\*hook)() = one;/int (*hook)() = two;/' hook=2
check stdfunction game.cpp 's/callback = \[\] { return 1; }/callback = [] { return 17; }/' cb=17
check map game.cpp 's/{{"a", 1}}/{{"a", 18}}/' map=18
check strvector game.cpp 's/{"n1"}/{"n19"}/' vec=n19
check conststring game.cpp 's/label = "s1"/label = "s20"/' str=s20
check uniqueptr game.cpp 's/new int(1)/new int(21)/' own=21
check chararray game.cpp 's/buffer\[\] = "b1"/buffer[] = "b2"/' buf=b2
check intarray game.cpp 's/{1, 0, 0, 0}/{22, 0, 0, 0}/' arr=22
check double game.cpp 's/pi = 1.0/pi = 23.0/' dbl=23
check bool game.cpp 's/flag = false/flag = true/' flag=1
check longlong game.cpp 's/big = 1;/big = 24;/' big=24
check ctorglobal game.cpp 's/v(1) {}/v(25) {}/' holder=25
check recursion game.cpp 's/recurse(n - 1) : 1;/recurse(n - 1) : 26;/' rec=26
check exception game.cpp 's/throw 1;/throw 27;/' thr=27
check signature game.cpp 's/static int sig(int a) { return a; }/static int sig(int a, int b = 28) { return a * b; }/' sig=28
check newfunction game.cpp 's/^static int thrower/static int extra() { return 29; }\nstatic int thrower/; s/return e; } }/return e + extra(); } }/' thr=56
check newvirtual lib.h 's/virtual int first() { return 1; } };/virtual int zero() { return 0; } virtual int first() { return 1; } };/' "virt=1"
check virtbody game.cpp 's/int first() override { return 1; }/int first() override { return 30; }/' virt=30
check vorder lib.h 's/virtual int zero() { return 0; } virtual int first() { return 1; }/virtual int first() { return 1; } virtual int zero() { return 0; }/' "virt=30"
check macro game.cpp 's/return std::snprintf(out, n,/#define TAIL 31\n    return std::snprintf(out, n,/; s/virt=%d ;/virt=%d tail=%d ;/; s/thrower(), sig(1), shape->first());/thrower(), sig(1), shape->first(), TAIL);/' tail=31
echo "ok edits"
