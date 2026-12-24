// Edit this file while HRRuntime is running.
#include <hrcpp/module.h>
#include <cstdio>

HR_EXPORT void tick(int* frame)
{
    std::printf("frame %d\n", ++*frame);
}
