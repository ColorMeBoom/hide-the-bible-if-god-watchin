#pragma once
#include <cstdio>

inline int g_failures = 0;
#define CHECK(condition)                                                                                      \
    do {                                                                                                      \
        if (!(condition)) {                                                                                   \
            ++g_failures;                                                                                     \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);                               \
        }                                                                                                     \
    } while (false)
