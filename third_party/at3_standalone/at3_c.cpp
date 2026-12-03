// The C side of at3_decoders.h over the decoders' C++ entry points.
#include <cstdlib>

#include "at3_decoders.h"

struct ATRAC3Context;
struct ATRAC3PContext;
ATRAC3Context *atrac3_alloc(int channels, int *block_align, const uint8_t *extra_data, int extra_data_size);
void atrac3_free(ATRAC3Context *ctx);
void atrac3_flush_buffers(ATRAC3Context *ctx);
int  atrac3_decode_frame(ATRAC3Context *ctx, float *out_data[2], int *nb_samples, const uint8_t *buf, int buf_size);
ATRAC3PContext *atrac3p_alloc(int channels, int *block_align);
void atrac3p_free(ATRAC3PContext *ctx);
void atrac3p_flush_buffers(ATRAC3PContext *ctx);
int  atrac3p_decode_frame(ATRAC3PContext *ctx, float *out_data[2], int *nb_samples, const uint8_t *buf, int buf_size);

struct at3_decoder {
    ATRAC3Context  *a3;
    ATRAC3PContext *a3p;
};

extern "C" at3_decoder *at3_open(int plus, int channels, int block_align, const uint8_t *extra, int extra_size) {
    at3_decoder *d = static_cast<at3_decoder *>(std::calloc(1, sizeof *d));
    if (!d) return nullptr;
    if (plus) d->a3p = atrac3p_alloc(channels, &block_align);
    else      d->a3  = atrac3_alloc(channels, &block_align, extra, extra_size);
    if (!d->a3 && !d->a3p) { std::free(d); return nullptr; }
    return d;
}

extern "C" int at3_decode(at3_decoder *d, const uint8_t *frame, int size, float *left, float *right, int *samples) {
    float *out[2] = { left, right };
    *samples = 0;
    return d->a3p ? atrac3p_decode_frame(d->a3p, out, samples, frame, size)
                  : atrac3_decode_frame(d->a3, out, samples, frame, size);
}

extern "C" void at3_flush(at3_decoder *d) {
    if (d->a3p) atrac3p_flush_buffers(d->a3p);
    if (d->a3)  atrac3_flush_buffers(d->a3);
}

extern "C" void at3_close(at3_decoder *d) {
    if (!d) return;
    if (d->a3p) atrac3p_free(d->a3p);
    if (d->a3)  atrac3_free(d->a3);
    std::free(d);
}
