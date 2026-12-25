// Nothing from hrcpp here: run `hrcpp` in this directory and edit game.cpp while this runs.
#include <cstdio>
#include <unistd.h>

int tick(int frame);

int main()
{
    for (int frame = 1;; ++frame) // the frame count stays through a patch
    {
        std::printf("frame %d score %d\n", frame, tick(frame));
        std::fflush(stdout);
        usleep(500000);
    }
}
