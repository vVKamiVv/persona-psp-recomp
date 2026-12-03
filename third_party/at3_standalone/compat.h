/* The small part of FFmpeg's libavutil (macros.h, error.h, log.h,
 * mem_internal.h, bswap.h) that the extracted ATRAC decoders use.
 * Definitions follow FFmpeg's; LGPL-2.1-or-later like the rest of this folder. */
#pragma once

#include <stdlib.h>

#if defined(__GNUC__) || defined(__clang__)
#define DECLARE_ALIGNED(n, t, v)   t __attribute__((aligned(n))) v
#define DECLARE_ASM_CONST(n, t, v) static const t __attribute__((aligned(n))) v
#define av_restrict __restrict__
#elif defined(_MSC_VER)
#define DECLARE_ALIGNED(n, t, v)   __declspec(align(n)) t v
#define DECLARE_ASM_CONST(n, t, v) __declspec(align(n)) static const t v
#define av_restrict __restrict
#pragma warning(disable: 4305 4244 4101)
#else
#define DECLARE_ALIGNED(n, t, v)   t v
#define DECLARE_ASM_CONST(n, t, v) static const t v
#define av_restrict
#endif

#define AV_HAVE_FAST_UNALIGNED 0
#define AV_INPUT_BUFFER_PADDING_SIZE 32

#define LOCAL_ALIGNED(bits, type, name, subscript) type name subscript
#define av_alias
#define av_unused
#define av_assert0(cond)
#define av_assert1(cond)
#define av_assert2(cond)
#define av_printf_format(a, b)
#define avpriv_report_missing_feature(...)

#define MKTAG(a, b, c, d) ((a) | ((b) << 8) | ((c) << 16) | ((unsigned)(d) << 24))
#define AVERROR(e)   (-(e))
#define AVUNERROR(e) (-(e))
#define FFERRTAG(a, b, c, d) (-(int)MKTAG(a, b, c, d))
#define AVERROR_INVALIDDATA  FFERRTAG('I', 'N', 'D', 'A')
#define AVERROR_PATCHWELCOME FFERRTAG('P', 'A', 'W', 'E')

#define AV_LOG_ERROR   16
#define AV_LOG_WARNING 24
#define AV_LOG_INFO    32
#define AV_LOG_VERBOSE 40
#define AV_LOG_DEBUG   48
#define AV_LOG_TRACE   56
void av_log(int level, const char *fmt, ...);

#define FFABS(a) ((a) >= 0 ? (a) : (-(a)))
#define FFMAX(a, b) ((a) > (b) ? (a) : (b))
#define FFMIN(a, b) ((a) > (b) ? (b) : (a))
#define FFSWAP(type, a, b) do { type SWAP_tmp = b; b = a; a = SWAP_tmp; } while (0)
#define FF_ARRAY_ELEMS(a) (sizeof(a) / sizeof((a)[0]))

#define AV_BSWAP16C(x) (((x) << 8 & 0xff00) | ((x) >> 8 & 0x00ff))
#define AV_BSWAP32C(x) (AV_BSWAP16C(x) << 16 | AV_BSWAP16C((x) >> 16))
#define av_be2ne32(x) AV_BSWAP32C((x))
