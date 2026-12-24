#include "hrcpp/hrcpp.h"

#include <chrono>
#include <thread>

int main()
{
    hrcpp::HotReloader reloader;
    reloader.addSourceDirectory(HRTEST_DIR);
    reloader.build();

    int frame = 0; // owned by the host, so it survives reloads
    while (true)
    {
        reloader.update();
        if (auto* tick = reloader.function<void(int*)>("tick")) tick(&frame);
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
}
