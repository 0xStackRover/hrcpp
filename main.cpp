#define HRCPP_IMPLEMENTATION
#include "hrcpp.h"
#include <cstdio>
#include <dlfcn.h>
#include <unistd.h>

int main()
{
    hrcpp::HotReloader reloader;
    if (!reloader.loadConfig()) return 1;
    reloader.update(); // attaches, so that what is opened next is a plugin
    void* a = dlopen("./liba.so", RTLD_NOW);
    for (;;)
    {
        reloader.update();
        if (a && access("close-a", F_OK) == 0) dlclose(a), a = nullptr;
        std::printf("open %d\n", a ? reinterpret_cast<int (*)()>(dlsym(a, "plugin_update"))() : 0);
        std::fflush(stdout);
        usleep(100000);
    }
}
