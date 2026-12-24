#!/bin/sh
# Stands for your engine's build, e.g. "cmake --build build --target gameplay".
# GCC needs -fno-gnu-unique so the old library can unload.
c++ -shared -fPIC -fno-gnu-unique -D'HR_EXPORT=extern "C"' game/game.cpp -o game.so
