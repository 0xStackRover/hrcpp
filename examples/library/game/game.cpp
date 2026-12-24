// Edit this file while the host is running.
#include <cstdio>

HR_EXPORT void tick(int* frame)
{
    std::printf("frame %d\n", ++*frame);
    std::fflush(stdout);
}
