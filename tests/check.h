#pragma once

#include <cmath>
#include <cstdio>
#include <string>

// Small test helpers: a failed check is printed and counted, and the test goes on
inline int g_checks = 0;
inline int g_failures = 0;

inline bool check(bool ok, const std::string& what)
{
    ++g_checks;
    if (!ok)
    {
        ++g_failures;
        std::printf("  FAILED: %s\n", what.c_str());
    }
    return ok;
}

inline bool checkNear(double value, double expected, double relative, const std::string& what)
{
    const bool ok = std::abs(value - expected) <= std::abs(expected) * relative + 1e-12;
    return check(
        ok, what + ": got " + std::to_string(value) + ", expected " + std::to_string(expected));
}

inline int report(const char* name)
{
    std::printf("%s: %d checks, %d failed\n", name, g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
