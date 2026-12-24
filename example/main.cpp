#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"

#include <thread>

int main(int argc, char** argv)
{
    hrcpp::HotReloader reloader;
    reloader.addSourceDirectory(argc > 1 ? argv[1] : HRCPP_EXAMPLE_DIR);
    reloader.build();

    int frame = 0; // owned by the host, so it survives reloads
    while (true)
    {
        reloader.update();
        if (auto* tick = reloader.function<void(int*)>("tick")) tick(&frame);
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
}
