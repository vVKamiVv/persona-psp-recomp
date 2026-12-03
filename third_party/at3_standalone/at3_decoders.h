/* C interface to the ATRAC3 / ATRAC3+ decoders in this folder (at3_c.cpp).
 * at3_decode takes one block_align-sized frame and writes `*samples` float
 * samples (-1..1) per channel into left and right (right is unused for mono);
 * it returns the bytes consumed or a negative error. Call at3_flush after a seek. */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AT3_MAX_SAMPLES 2048   /* per frame per channel: 1024 for ATRAC3, 2048 for ATRAC3+ */

typedef struct at3_decoder at3_decoder;

at3_decoder *at3_open(int plus, int channels, int block_align, const uint8_t *extra, int extra_size);
int  at3_decode(at3_decoder *d, const uint8_t *frame, int size, float *left, float *right, int *samples);
void at3_flush(at3_decoder *d);
void at3_close(at3_decoder *d);

#ifdef __cplusplus
}
#endif
