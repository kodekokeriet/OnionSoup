/* CPU versions of fill and blit. Used on PC, and on Miyoo when the MI_GFX
 * engine refuses an operation. They also define what the hardware path
 * must produce. */
#include "soup_internal.h"

static inline uint32_t get_argb(const soup_surface *s, const uint8_t *p, int x, int y)
{
    const uint8_t *row = p + (size_t)y * s->pitch;
    if (s->bpp == 2)
        return soup_to_argb(s, ((const uint16_t *)row)[x]);
    return ((const uint32_t *)row)[x];
}

static inline uint32_t get_raw(const soup_surface *s, const uint8_t *p, int x, int y)
{
    const uint8_t *row = p + (size_t)y * s->pitch;
    return s->bpp == 2 ? ((const uint16_t *)row)[x] : ((const uint32_t *)row)[x];
}

static inline void put_argb(soup_surface *s, uint8_t *p, int x, int y, uint32_t argb)
{
    uint8_t *row = p + (size_t)y * s->pitch;
    if (s->bpp == 2)
        ((uint16_t *)row)[x] = (uint16_t)soup_from_argb(s, argb);
    else
        ((uint32_t *)row)[x] = argb;
}

static inline uint32_t blend(uint32_t src, uint32_t dst)
{
    uint32_t a = src >> 24;
    if (a == 255)
        return src;
    if (a == 0)
        return dst;
    uint32_t ia = 255 - a;
    uint32_t rb = (((src & 0xff00ff) * a + (dst & 0xff00ff) * ia) >> 8) & 0xff00ff;
    uint32_t g = (((src & 0x00ff00) * a + (dst & 0x00ff00) * ia) >> 8) & 0x00ff00;
    uint32_t oa = a + (((dst >> 24) * ia) >> 8);
    return (oa << 24) | rb | g;
}

void soft_fill(soup_surface *dst, const soup_rect *r, uint32_t color)
{
    soup_rect_fill_cpu(dst, r->x, r->y, r->w, r->h, color);
}

void soft_blit(soup_surface *src, const soup_rect *sr, soup_surface *dst, const soup_rect *dr,
               int flags, uint32_t key)
{
    const uint8_t *sp = soup_pixels(src);
    uint8_t *dp = soup_pixels(dst);
    /* 16.16 steps; sample pixel centers like the hardware scaler does */
    uint32_t stepx = ((uint32_t)sr->w << 16) / (uint32_t)dr->w;
    uint32_t stepy = ((uint32_t)sr->h << 16) / (uint32_t)dr->h;
    for (int j = 0; j < dr->h; j++) {
        int jy = (flags & SOUP_BLIT_FLIP_Y) ? dr->h - 1 - j : j;
        int sy = sr->y + (int)((jy * stepy + stepy / 2) >> 16);
        for (int i = 0; i < dr->w; i++) {
            int ix = (flags & SOUP_BLIT_FLIP_X) ? dr->w - 1 - i : i;
            int sx = sr->x + (int)((ix * stepx + stepx / 2) >> 16);
            if ((flags & SOUP_BLIT_COLORKEY) && get_raw(src, sp, sx, sy) == key)
                continue;
            uint32_t c = get_argb(src, sp, sx, sy);
            if (flags & SOUP_BLIT_BLEND)
                c = blend(c, get_argb(dst, dp, dr->x + i, dr->y + j));
            put_argb(dst, dp, dr->x + i, dr->y + j, c);
        }
    }
}
