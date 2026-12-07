/*
 * Soup SDK - native games for Miyoo Mini / Mini+ on Onion Soup.
 *
 * No emulator, no SDL on the device: the game talks straight to the
 * framebuffer, the MI_GFX 2D engine, the MI_AO audio output and the evdev
 * input device. On a PC the same game builds against SDL2 for development.
 *
 * Model in one paragraph:
 *   - soup_init() opens everything and gives you a canvas (soup_screen())
 *     at the resolution YOU choose (for example 320x240).
 *   - Each frame: read input, draw into the canvas (CPU and/or MI_GFX),
 *     then call soup_frame(). It scales the canvas to the panel with the
 *     MI_GFX engine (free on the CPU), shows it, keeps the frame rate and
 *     polls input. It returns 0 when the game should quit.
 *   - Surfaces live in physically contiguous memory so the MI_GFX engine
 *     can read and write them. Call soup_pixels() before touching pixels
 *     with the CPU; the SDK handles cache flushes and fences for you.
 */
#ifndef SOUP_H
#define SOUP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SOUP_VERSION "0.1.0"

/* ---------------------------------------------------------------- setup */

enum soup_format {
    SOUP_RGB565 = 0,   /* 16 bit, half the memory traffic: the fast default */
    SOUP_ARGB8888 = 1, /* 32 bit with alpha: for sprites that blend */
};

/* Audio callback: fill `frames` stereo frames (interleaved L,R int16).
 * Runs on the audio thread: keep it short and lock-free if you can. */
typedef void (*soup_audio_fn)(void *user, int16_t *out, int frames);

typedef struct soup_config {
    int width, height;      /* canvas size, 0 = panel size */
    int format;             /* enum soup_format for the canvas */
    int fps;                /* target frame rate, 0 = 60 */
    int audio_rate;         /* 0 = no audio, else e.g. 44100 or 48000 */
    soup_audio_fn audio_cb; /* required when audio_rate > 0 */
    void *audio_user;
    const char *title;      /* window title on PC */
} soup_config;

/* Returns 0 on success, -1 on failure (see stderr). */
int soup_init(const soup_config *cfg);
void soup_quit(void);

/* Physical panel size (640x480 on Mini/Mini+, 750x560 on Mini v4). */
int soup_panel_w(void);
int soup_panel_h(void);

/* -------------------------------------------------------------- surfaces */

typedef struct soup_surface soup_surface;

typedef struct soup_rect {
    int x, y, w, h;
} soup_rect;

soup_surface *soup_screen(void); /* the canvas; do not free */
soup_surface *soup_surface_new(int w, int h, int format);
void soup_surface_free(soup_surface *s);
int soup_surface_w(const soup_surface *s);
int soup_surface_h(const soup_surface *s);
int soup_surface_format(const soup_surface *s);
int soup_surface_pitch(const soup_surface *s); /* bytes per row */

/* CPU access. Waits for pending MI_GFX work on the surface and marks it as
 * CPU-written, so the next hardware operation flushes the cache first.
 * Returns uint16_t* rows for RGB565, uint32_t* rows for ARGB8888. */
void *soup_pixels(soup_surface *s);

/* Color in the surface's own format, from 8-bit components. */
uint32_t soup_rgb(const soup_surface *s, int r, int g, int b);
uint32_t soup_rgba(const soup_surface *s, int r, int g, int b, int a);

/* --------------------------------------------- hardware 2D (MI_GFX) ops */

enum soup_blit_flags {
    SOUP_BLIT_COPY = 0,
    SOUP_BLIT_BLEND = 1 << 0,    /* use source alpha (ARGB8888 source) */
    SOUP_BLIT_COLORKEY = 1 << 1, /* skip pixels equal to the key color */
    SOUP_BLIT_FLIP_X = 1 << 2,
    SOUP_BLIT_FLIP_Y = 1 << 3,
};

/* Fill a rectangle (NULL = whole surface). Color from soup_rgb(). */
void soup_fill(soup_surface *dst, const soup_rect *r, uint32_t color);

/* Copy src rect to dst rect. Different sizes = hardware scaling.
 * NULL rect = whole surface. `key` is used with SOUP_BLIT_COLORKEY and is
 * in the source surface's format. */
void soup_blit(soup_surface *src, const soup_rect *sr, soup_surface *dst, const soup_rect *dr,
               int flags, uint32_t key);

/* Wait until every queued hardware operation is done. Rarely needed:
 * soup_pixels() and soup_frame() already do it. */
void soup_gfx_sync(void);

/* ------------------------------------------------- CPU drawing (NEON) */

void soup_clear(soup_surface *s, uint32_t color); /* NEON memset */
void soup_rect_fill_cpu(soup_surface *s, int x, int y, int w, int h, uint32_t color);
void soup_line(soup_surface *s, int x0, int y0, int x1, int y1, uint32_t color);
/* Built-in 8x12 font, ASCII 32..126, `scale` >= 1. Returns end x. */
int soup_text(soup_surface *s, int x, int y, const char *text, uint32_t color, int scale);

/* ------------------------------------------------------------- frame */

/* Present the canvas, keep the frame rate, poll input.
 * Returns 0 when the game should quit (window closed on PC). */
int soup_frame(void);

/* Microseconds since soup_init(). */
uint64_t soup_ticks_us(void);
/* Seconds the previous frame took (for movement). */
float soup_dt(void);

/* ------------------------------------------------------------- input */

enum soup_button {
    SOUP_UP = 1 << 0,
    SOUP_DOWN = 1 << 1,
    SOUP_LEFT = 1 << 2,
    SOUP_RIGHT = 1 << 3,
    SOUP_A = 1 << 4,
    SOUP_B = 1 << 5,
    SOUP_X = 1 << 6,
    SOUP_Y = 1 << 7,
    SOUP_L1 = 1 << 8,
    SOUP_R1 = 1 << 9,
    SOUP_L2 = 1 << 10,
    SOUP_R2 = 1 << 11,
    SOUP_SELECT = 1 << 12,
    SOUP_START = 1 << 13,
    SOUP_MENU = 1 << 14,
};

uint32_t soup_held(void);     /* buttons down now */
uint32_t soup_pressed(void);  /* went down this frame */
uint32_t soup_released(void); /* went up this frame */

/* ------------------------------------------------------------- audio */

/* Pause/resume the audio callback (e.g. on a pause menu). */
void soup_audio_pause(int paused);

#ifdef __cplusplus
}
#endif

#endif
