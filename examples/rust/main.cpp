// A module in another compiled language: anything that builds a shared library with C symbols.
#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"

#include <thread>

int main()
{
    hrcpp::HotReloader reloader;
    reloader.addSourceDirectory(".");
    reloader.addWatchExtension(".rs");
    reloader.setBuildCommand("rustc --edition 2021 --crate-type cdylib game.rs -o libgame.so", "libgame.so");
    reloader.build();

    int frame = 0; // owned by the host, so it survives reloads
    while (true)
    {
        reloader.update();
        if (auto* tick = reloader.function<void(int*)>("tick")) tick(&frame);
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
}
