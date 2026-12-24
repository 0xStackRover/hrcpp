// Include this in code that gets hot reloaded.
#pragma once

#ifdef _WIN32
    #define HR_EXPORT extern "C" __declspec(dllexport)
#else
    #define HR_EXPORT extern "C" __attribute__((visibility("default")))
#endif
