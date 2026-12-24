#include <chrono>
#include <cstdio>
#include <thread>

int main()
{
    for (;;)
    {
        std::puts("hello");
        std::fflush(stdout);
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
}
