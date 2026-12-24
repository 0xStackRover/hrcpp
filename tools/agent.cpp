// Loaded into your program by the hrcpp command (LD_PRELOAD). It replaces changed functions while
// the program runs, using the same code as the library.
#define HRCPP_AGENT
#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"

#include <cstdlib>
#include <sstream>

namespace
{
    void run(hrcpp::HotReloader* reloader)
    {
        for (;;)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            // A program that uses the library patches itself, when it chooses to.
            if (std::getenv("HRCPP_LIBRARY")) return;
            reloader->update();
        }
    }

    __attribute__((constructor)) void start()
    {
        const char* objects = std::getenv("HRCPP_OBJECTS");
        if (!objects) return;
        // Programs without room for jumps, such as the shell that starts yours, are left alone.
        std::vector<hrcpp::detail::Module> modules;
        dl_iterate_phdr(hrcpp::detail::addModule, &modules);
        bool patchable = false;
        for (const hrcpp::detail::Module& module : modules)
            for (const hrcpp::detail::Symbol& symbol : hrcpp::detail::readSymbols(module.path))
                patchable = patchable ||
                            (symbol.function && hrcpp::detail::hasRoomForJump(module.base + symbol.value, symbol.size));
        if (!patchable) return;

        // Never destroyed: the program may still be running patched code when it exits.
        auto* reloader = new hrcpp::HotReloader;
        std::istringstream list(objects);
        for (std::string directory; std::getline(list, directory);)
            reloader->patchProgram(directory);
        // Attach before main() runs: a build finishing later must count as a change.
        reloader->build();
        std::thread(run, reloader).detach();
    }
} // namespace
