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
        // The program claims the process tree: what it starts (compilers, tools) is left alone. The
        // process id stays the same across a restart.
        const char* const claimed = std::getenv("HRCPP_PID");
        const std::string self = std::to_string(getpid());
        if (claimed && self != claimed) return;

        // Only the program itself counts, so the shell that starts it is left alone.
        std::vector<hrcpp::detail::Module> modules;
        dl_iterate_phdr(hrcpp::detail::addModule, &modules);
        bool patchable = false;
        for (const hrcpp::detail::Symbol& symbol : hrcpp::detail::readSymbols(modules.front().path))
            patchable = patchable || (symbol.function &&
                                      hrcpp::detail::hasRoomForJump(modules.front().base + symbol.value, symbol.size));
        if (!patchable)
        {
            char file[4096] = {};
            const char* const project = std::getenv("HRCPP_PROJECT");
            if (project && readlink("/proc/self/exe", file, sizeof file - 1) > 0 &&
                std::string(file).compare(0, std::strlen(project) + 1, std::string(project) + "/") == 0)
                hrcpp::detail::note("error: " + std::string(file) +
                                    " was not built for patching: build all of it again (make -B)");
            return;
        }
        setenv("HRCPP_PID", self.c_str(), 1);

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
