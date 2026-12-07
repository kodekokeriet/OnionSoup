/* Soup SDK core: platform-independent part. */
#define _POSIX_C_SOURCE 200809L
#include "soup_internal.h"
#include "soup_font.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static struct {
    int ready;
    int panel_w, panel_h;
    int fps;
    soup_surface *screen;
    uint64_t t0, last_frame, next_frame;
    float dt;
    uint32_t held, prev;
    int audio;
} S;

static uint64_t now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static void sleep_until(uint64_t t)
{
    uint64_t n = now_us();
    if (t <= n)
        return;
    struct timespec ts = {(time_t)((t - n) / 1000000u), (long)((t - n) % 1000000u) * 1000};
    nanosleep(&ts, NULL);
}

int soup_init(const soup_config *cfg)
{
    if (S.ready)
        return 0;
    soup_config c = cfg ? *cfg : (soup_config){0};
    if (backend_init(&c, &S.panel_w, &S.panel_h) != 0)
        return -1;
    S.ready = 1;
    S.fps = c.fps > 0 ? c.fps : 60;
    int w = c.width > 0 ? c.width : S.panel_w;
    int h = c.height > 0 ? c.height : S.panel_h;
    S.screen = soup_surface_new(w, h, c.format);
    if (!S.screen) {
        fprintf(stderr, "soup: could not allocate the %dx%d canvas\n", w, h);
        soup_quit();
        return -1;
    }
    soup_clear(S.screen, 0);
    if (c.audio_rate > 0 && c.audio_cb) {
        if (backend_audio_start(c.audio_rate, c.audio_cb, c.audio_user) == 0)
            S.audio = 1;
        else
            fprintf(stderr, "soup: audio unavailable, continuing without sound\n");
    }
    S.t0 = S.last_frame = now_us();
    S.next_frame = S.t0;
    S.dt = 1.0f / (float)S.fps;
    backend_poll_input(&S.held);
    S.prev = S.held;
    return 0;
}

void soup_quit(void)
{
    if (!S.ready)
        return;
    if (S.audio)
        backend_audio_stop();
    S.audio = 0;
    if (S.screen)
        soup_surface_free(S.screen);
    S.screen = NULL;
    backend_quit();
    S.ready = 0;
}

int soup_panel_w(void) { return S.panel_w; }
int soup_panel_h(void) { return S.panel_h; }
soup_surface *soup_screen(void) { return S.screen; }

/* ------------------------------------------------------------ surfaces */

soup_surface *soup_surface_new(int w, int h, int format)
{
    if (w <= 0 || h <= 0 || (format != SOUP_RGB565 && format != SOUP_ARGB8888))
        return NULL;
    soup_surface *s = calloc(1, sizeof *s);
    if (!s)
        return NULL;
    s->w = w;
    s->h = h;
    s->format = format;
    s->bpp = format == SOUP_RGB565 ? 2 : 4;
    s->pitch = (w * s->bpp + 15) & ~15; /* MI_GFX wants 16-byte aligned rows */
    s->size = (uint32_t)s->pitch * (uint32_t)h;
    if (backend_surface_alloc(s) != 0) {
        free(s);
        return NULL;
    }
    return s;
}

void soup_surface_free(soup_surface *s)
{
    if (!s)
        return;
    backend_sync();
    backend_surface_free(s);
    free(s);
}

int soup_surface_w(const soup_surface *s) { return s->w; }
int soup_surface_h(const soup_surface *s) { return s->h; }
int soup_surface_format(const soup_surface *s) { return s->format; }
int soup_surface_pitch(const soup_surface *s) { return s->pitch; }

void *soup_pixels(soup_surface *s)
{
    backend_cpu_access(s);
    s->cpu_dirty = 1;
    return s->pixels;
}

uint32_t soup_rgba(const soup_surface *s, int r, int g, int b, int a)
{
    if (s->format == SOUP_RGB565)
        return (uint32_t)(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | ((b & 0xf8) >> 3));
    return ((uint32_t)(a & 255) << 24) | ((uint32_t)(r & 255) << 16) | ((uint32_t)(g & 255) << 8) |
           (uint32_t)(b & 255);
}

uint32_t soup_rgb(const soup_surface *s, int r, int g, int b) { return soup_rgba(s, r, g, b, 255); }

uint32_t soup_to_argb(const soup_surface *s, uint32_t c)
{
    if (s->format == SOUP_ARGB8888)
        return c;
    uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    return 0xff000000u | ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
}

uint32_t soup_from_argb(const soup_surface *s, uint32_t argb)
{
    return soup_rgba(s, (argb >> 16) & 255, (argb >> 8) & 255, argb & 255, argb >> 24);
}

int soup_clip(const soup_surface *s, const soup_rect *in, soup_rect *out)
{
    soup_rect r = in ? *in : (soup_rect){0, 0, s->w, s->h};
    if (r.x < 0) {
        r.w += r.x;
        r.x = 0;
    }
    if (r.y < 0) {
        r.h += r.y;
        r.y = 0;
    }
    if (r.x + r.w > s->w)
        r.w = s->w - r.x;
    if (r.y + r.h > s->h)
        r.h = s->h - r.y;
    *out = r;
    return r.w > 0 && r.h > 0;
}

/* ------------------------------------------------------- 2D operations */

void soup_fill(soup_surface *dst, const soup_rect *r, uint32_t color)
{
    soup_rect c;
    if (!soup_clip(dst, r, &c))
        return;
    if (backend_fill(dst, &c, color) != 0)
        soft_fill(dst, &c, color);
}

/* Clip a (possibly scaled) blit on both sides, keeping the scale factor. */
static int clip_pair(const soup_surface *src, soup_rect *sr, const soup_surface *dst, soup_rect *dr,
                     int flags)
{
    if (sr->w <= 0 || sr->h <= 0 || dr->w <= 0 || dr->h <= 0)
        return 0;
    /* work in 16.16 fixed point: source pixels per destination pixel */
    int64_t sx = ((int64_t)sr->w << 16) / dr->w, sy = ((int64_t)sr->h << 16) / dr->h;
    soup_rect d;
    if (!soup_clip(dst, dr, &d))
        return 0;
    int cl = d.x - dr->x, ct = d.y - dr->y;
    int cr = (dr->x + dr->w) - (d.x + d.w), cb = (dr->y + dr->h) - (d.y + d.h);
    /* with mirroring, cutting the left of the destination cuts the right of the source */
    if (flags & SOUP_BLIT_FLIP_X) {
        int t = cl;
        cl = cr;
        cr = t;
    }
    if (flags & SOUP_BLIT_FLIP_Y) {
        int t = ct;
        ct = cb;
        cb = t;
    }
    soup_rect s = {sr->x + (int)((cl * sx) >> 16), sr->y + (int)((ct * sy) >> 16),
                   sr->w - (int)(((cl + cr) * sx) >> 16), sr->h - (int)(((ct + cb) * sy) >> 16)};
    soup_rect s2;
    if (!soup_clip(src, &s, &s2))
        return 0;
    if (s2.x != s.x || s2.y != s.y || s2.w != s.w || s2.h != s.h)
        return 0; /* source rect outside the source surface: caller bug */
    *sr = s2;
    *dr = d;
    return 1;
}

void soup_blit(soup_surface *src, const soup_rect *sr, soup_surface *dst, const soup_rect *dr,
               int flags, uint32_t key)
{
    soup_rect s = sr ? *sr : (soup_rect){0, 0, src->w, src->h};
    soup_rect d = dr ? *dr : (soup_rect){0, 0, dst->w, dst->h};
    if (!clip_pair(src, &s, dst, &d, flags))
        return;
    if (backend_blit(src, &s, dst, &d, flags, key) != 0)
        soft_blit(src, &s, dst, &d, flags, key);
}

void soup_gfx_sync(void) { backend_sync(); }

/* --------------------------------------------------------- CPU drawing */

void soup_rect_fill_cpu(soup_surface *s, int x, int y, int w, int h, uint32_t color)
{
    soup_rect c;
    if (!soup_clip(s, &(soup_rect){x, y, w, h}, &c))
        return;
    uint8_t *p = soup_pixels(s);
    for (int j = 0; j < c.h; j++) {
        uint8_t *row = p + (size_t)(c.y + j) * s->pitch + (size_t)c.x * s->bpp;
        if (s->bpp == 2)
            soup_fill16((uint16_t *)row, (uint16_t)color, c.w);
        else
            soup_fill32((uint32_t *)row, color, c.w);
    }
}

void soup_clear(soup_surface *s, uint32_t color)
{
    /* rows are padded to 16 bytes; filling the padding too is harmless */
    uint8_t *p = soup_pixels(s);
    if (s->bpp == 2)
        soup_fill16((uint16_t *)p, (uint16_t)color, (int)(s->size / 2));
    else
        soup_fill32((uint32_t *)p, color, (int)(s->size / 4));
}

static inline void put(soup_surface *s, uint8_t *p, int x, int y, uint32_t c)
{
    if ((unsigned)x >= (unsigned)s->w || (unsigned)y >= (unsigned)s->h)
        return;
    if (s->bpp == 2)
        ((uint16_t *)(p + (size_t)y * s->pitch))[x] = (uint16_t)c;
    else
        ((uint32_t *)(p + (size_t)y * s->pitch))[x] = c;
}

void soup_line(soup_surface *s, int x0, int y0, int x1, int y1, uint32_t color)
{
    uint8_t *p = soup_pixels(s);
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        put(s, p, x0, y0, color);
        if (x0 == x1 && y0 == y1)
            break;
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

int soup_text(soup_surface *s, int x, int y, const char *text, uint32_t color, int scale)
{
    if (scale < 1)
        scale = 1;
    uint8_t *p = soup_pixels(s);
    for (; *text; text++) {
        unsigned char ch = (unsigned char)*text;
        if (ch < 32 || ch > 126)
            ch = '?';
        const unsigned char *g = soup_font[ch - 32];
        for (int r = 0; r < SOUP_FONT_H; r++)
            for (int b = 0; b < SOUP_FONT_W; b++)
                if (g[r] & (0x80 >> b))
                    for (int yy = 0; yy < scale; yy++)
                        for (int xx = 0; xx < scale; xx++)
                            put(s, p, x + b * scale + xx, y + r * scale + yy, color);
        x += SOUP_FONT_W * scale;
    }
    return x;
}

/* --------------------------------------------------------------- frame */

int soup_frame(void)
{
    /* wait for the frame's slot, then show it: even spacing on screen */
    uint64_t period = 1000000u / (unsigned)S.fps;
    S.next_frame += period;
    uint64_t n = now_us();
    if (S.next_frame + period < n) /* far behind (loading, pause): resync */
        S.next_frame = n;
    sleep_until(S.next_frame);
    backend_present(S.screen);

    n = now_us();
    S.dt = (float)(n - S.last_frame) / 1e6f;
    if (S.dt > 0.1f)
        S.dt = 0.1f;
    S.last_frame = n;

    S.prev = S.held;
    return backend_poll_input(&S.held);
}

uint64_t soup_ticks_us(void) { return now_us() - S.t0; }
float soup_dt(void) { return S.dt; }

uint32_t soup_held(void) { return S.held; }
uint32_t soup_pressed(void) { return S.held & ~S.prev; }
uint32_t soup_released(void) { return ~S.held & S.prev; }

void soup_audio_pause(int paused)
{
    if (S.audio)
        backend_audio_pause(paused);
}
