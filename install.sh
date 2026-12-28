#!/bin/sh
# Installs the latest hrcpp. Needs curl, tar and g++ or clang++.
#   curl -fsSL https://raw.githubusercontent.com/0xStackRover/hrcpp/master/install.sh | sh
#   ... | sh -s -- /usr/local      (default prefix: ~/.local)
set -eu

# A function, so a half-downloaded script runs nothing.
main() {
    prefix=${1:-$HOME/.local}
    cxx=${CXX:-}
    [ -n "$cxx" ] || cxx=$(command -v g++ || command -v clang++) || { echo "hrcpp needs g++ or clang++" >&2; exit 1; }
    work=$(mktemp -d)
    trap 'rm -rf "$work"' EXIT

    # From a clone, install that; piped from curl, download master.
    case $0 in
        *install.sh) source=$(cd "$(dirname "$0")" && pwd) ;;
        *)
            curl -fsSL "${HRCPP_URL:-https://github.com/0xStackRover/hrcpp/archive/refs/heads/master.tar.gz}" \
                -o "$work/hrcpp.tar.gz"
            mkdir "$work/source"
            tar -xzf "$work/hrcpp.tar.gz" -C "$work/source" --strip-components=1
            source=$work/source
            ;;
    esac

    echo "building hrcpp with $cxx"
    # Unquoted: CXX may hold a launcher, e.g. "ccache g++".
    $cxx -std=c++11 -O2 -pthread -I"$source/include" "$source/tools/hrcpp.cpp" -o "$work/hrcpp" -ldl

    echo "building the helper that patches running programs"
    # With a C++ library of its own where there is a static one (libstdc++-static on some systems).
    agent() {
        $cxx -std=c++11 -O2 -pthread -shared -fPIC -fvisibility=hidden -Wl,-Bsymbolic -I"$source/include" \
            "$source/tools/agent.cpp" -o "$work/libhrcpp_agent.so" -ldl "$@"
    }
    agent -static-libstdc++ -Wl,--exclude-libs,ALL 2>/dev/null || agent

    version=$(sed -n 's/^project(hrcpp VERSION \([0-9.]*\).*/\1/p' "$source/CMakeLists.txt")
    sed -e 's|@CMAKE_INSTALL_INCLUDEDIR@|include|' -e "s|@PROJECT_VERSION@|$version|" \
        "$source/cmake/hrcpp.pc.in" > "$work/hrcpp.pc"

    install -d "$prefix/bin" "$prefix/include" "$prefix/share/pkgconfig" "$prefix/share/cmake/hrcpp"
    install -d "$prefix/lib/hrcpp"
    install -m 755 "$work/hrcpp" "$prefix/bin/hrcpp"
    install -m 644 "$work/libhrcpp_agent.so" "$prefix/lib/hrcpp/libhrcpp_agent.so"
    install -m 644 "$source/include/hrcpp.h" "$prefix/include/hrcpp.h"
    install -m 644 "$work/hrcpp.pc" "$prefix/share/pkgconfig/hrcpp.pc"
    install -m 644 "$source/cmake/hrcppConfig.cmake" "$prefix/share/cmake/hrcpp/hrcppConfig.cmake"

    echo "installed hrcpp $version to $prefix"
    case ":$PATH:" in
        *":$prefix/bin:"*) ;;
        *) echo "add $prefix/bin to your PATH" ;;
    esac
}

main "$@"
