#!/bin/sh
# Installs the hrcpp command, header and CMake/pkg-config files.
# usage: ./install.sh [PREFIX]   (default: ~/.local)
set -eu
cd "$(dirname "$0")"
prefix=${1:-$HOME/.local}
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release -DHRCPP_BUILD_EXAMPLE=OFF -DHRCPP_BUILD_TESTS=OFF
cmake --build "$build"
cmake --install "$build" --prefix "$prefix"
echo "installed to $prefix (make sure $prefix/bin is on PATH)"
