#include <cstdarg>
#include <cstdio>
#include <cstdlib>

#include "android/log.h"
#include "rendering/MeshBuffer.h"

int __android_log_print(int, const char* tag, const char* format, ...)
{
    if (!std::getenv("MOBILECAD_TEST_LOG"))
        return 0;
    std::va_list args;
    va_start(args, format);
    std::fprintf(stderr, "%s: ", tag);
    const int n = std::vfprintf(stderr, format, args);
    std::fputc('\n', stderr);
    va_end(args);
    return n;
}

namespace rendering
{
// The tests never create a buffer, but a part can own one
MeshBuffer::~MeshBuffer() = default;
}  // namespace rendering
