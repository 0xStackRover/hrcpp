// Your own build system builds the module; hrcpp only watches, runs it and loads the result.
#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"

#include <thread>

int main()
{
    hrcpp::HotReloader reloader;
    reloader.addSourceDirectory("game");
    reloader.setBuildCommand("sh build.sh", "game.so");
    reloader.build();

    int frame = 0; // owned by the host, so it survives reloads
    while (true)
    {
        reloader.update();
        if (auto* tick = reloader.function<void(int*)>("tick")) tick(&frame);
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
}
