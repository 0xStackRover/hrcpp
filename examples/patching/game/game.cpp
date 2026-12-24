// Edit this file while the host is running.
#include <cstdio>

int score = 0; // a module global: patching keeps its value
HR_EXPORT void tick(int* frame)
{
    std::printf("frame %d score %d\n", ++*frame, score += 1);
    std::fflush(stdout);
}
