/* astro_buf: a growable byte buffer (what an @serialize operand's dump writes into). */
#ifndef ASTRO_BUF_H
#define ASTRO_BUF_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct astro_buf {
    char *p;
    uint32_t len, capa;
} astro_buf;

static inline void
astro_buf_put(astro_buf *const b, const void *const src, const uint32_t n)
{
    if (b->len + n > b->capa) {
        b->capa = b->capa ? b->capa * 2 : 32;
        while (b->len + n > b->capa) b->capa *= 2;
        b->p = realloc(b->p, b->capa);
        if (!b->p) abort();
    }
    memcpy(b->p + b->len, src, n);
    b->len += n;
}

static inline void
astro_buf_put1(astro_buf *const b, const uint8_t ch)
{
    astro_buf_put(b, &ch, 1);
}

static inline void
astro_buf_put_u32(astro_buf *const b, const uint32_t v)   /* little endian */
{
    const uint8_t le[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    astro_buf_put(b, le, 4);
}

static inline void
astro_buf_free(astro_buf *const b)
{
    free(b->p);
    b->p = NULL; b->len = b->capa = 0;
}

#endif
