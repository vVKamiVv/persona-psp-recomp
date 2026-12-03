// av_log for the extracted decoders: errors and warnings to stderr, the rest dropped.
#include <cstdarg>
#include <cstdio>

#include "compat.h"

void av_log(int level, const char *fmt, ...) {
    if (level > AV_LOG_WARNING) return;
    va_list vl;
    va_start(vl, fmt);
    std::fputs("atrac: ", stderr);
    std::vfprintf(stderr, fmt, vl);
    std::fputc('\n', stderr);
    va_end(vl);
}
