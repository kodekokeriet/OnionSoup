/* PC backend for development: SDL2 window, keyboard, audio.
 * All 2D ops run on the CPU (soup_soft.c). Built with PLATFORM=host.
 *
 * Keys: arrows, A=X key, B=Z, X=S, Y=A, L1=Q, R1=W, L2=1, R2=2,
 * SELECT=right shift, START=Enter, MENU=Escape.
 * SOUP_HEADLESS=1 runs without a window (for automated tests);
 * SOUP_SHOT=file.ppm saves the last frame on quit. */
#include "soup_internal.h"

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
    SDL_Window *win;
    SDL_Renderer *ren;
    SDL_Texture *tex;
    int headless;
    soup_surface *last;
    SDL_AudioDeviceID audio;
    soup_audio_fn fn;
    void *user;
    int paused;
} H;

int backend_init(const soup_config *cfg, int *panel_w, int *panel_h)
{
    memset(&H, 0, sizeof H);
    *panel_w = 640;
    *panel_h = 480;
    if (getenv("SOUP_PANEL_V4")) { /* simulate the Mini v4 panel */
        *panel_w = 750;
        *panel_h = 560;
    }
    H.headless = getenv("SOUP_HEADLESS") != NULL;
    if (H.headless)
        return SDL_Init(0) == 0 ? 0 : -1;
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "soup: SDL_Init: %s\n", SDL_GetError());
        return -1;
    }
    H.win = SDL_CreateWindow(cfg->title ? cfg->title : "Soup SDK", SDL_WINDOWPOS_CENTERED,
                             SDL_WINDOWPOS_CENTERED, *panel_w, *panel_h, SDL_WINDOW_RESIZABLE);
    H.ren = H.win ? SDL_CreateRenderer(H.win, -1, SDL_RENDERER_ACCELERATED) : NULL;
    if (!H.ren) {
        fprintf(stderr, "soup: SDL window: %s\n", SDL_GetError());
        return -1;
    }
    SDL_RenderSetLogicalSize(H.ren, *panel_w, *panel_h);
    return 0;
}

static void save_ppm(const char *path, soup_surface *s)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    fprintf(f, "P6\n%d %d\n255\n", s->w, s->h);
    for (int y = 0; y < s->h; y++)
        for (int x = 0; x < s->w; x++) {
            uint8_t *row = s->pixels + (size_t)y * s->pitch;
            uint32_t c = soup_to_argb(s, s->bpp == 2 ? ((uint16_t *)row)[x] : ((uint32_t *)row)[x]);
            fputc((c >> 16) & 255, f);
            fputc((c >> 8) & 255, f);
            fputc(c & 255, f);
        }
    fclose(f);
}

void backend_quit(void)
{
    const char *shot = getenv("SOUP_SHOT");
    if (shot && H.last)
        save_ppm(shot, H.last);
    if (H.tex)
        SDL_DestroyTexture(H.tex);
    if (H.ren)
        SDL_DestroyRenderer(H.ren);
    if (H.win)
        SDL_DestroyWindow(H.win);
    SDL_Quit();
}

int backend_surface_alloc(soup_surface *s)
{
    s->pixels = aligned_alloc(16, (s->size + 15) & ~15u);
    s->phys = 0;
    return s->pixels ? 0 : -1;
}

void backend_surface_free(soup_surface *s)
{
    if (H.last == s) {
        const char *shot = getenv("SOUP_SHOT");
        if (shot)
            save_ppm(shot, s);
        H.last = NULL;
    }
    free(s->pixels);
    s->pixels = NULL;
}

int backend_fill(soup_surface *d, const soup_rect *r, uint32_t c)
{
    (void)d, (void)r, (void)c;
    return -1;
}

int backend_blit(soup_surface *s, const soup_rect *sr, soup_surface *d, const soup_rect *dr, int f,
                 uint32_t k)
{
    (void)s, (void)sr, (void)d, (void)dr, (void)f, (void)k;
    return -1;
}

void backend_sync(void) {}
void backend_cpu_access(soup_surface *s) { (void)s; }

void backend_present(soup_surface *c)
{
    H.last = c;
    if (H.headless)
        return;
    if (!H.tex) {
        H.tex = SDL_CreateTexture(H.ren,
                                  c->format == SOUP_RGB565 ? SDL_PIXELFORMAT_RGB565
                                                           : SDL_PIXELFORMAT_ARGB8888,
                                  SDL_TEXTUREACCESS_STREAMING, c->w, c->h);
    }
    SDL_UpdateTexture(H.tex, NULL, c->pixels, c->pitch);
    int pw, ph;
    SDL_RenderGetLogicalSize(H.ren, &pw, &ph);
    /* same fit as on the device */
    SDL_Rect v;
    if ((int64_t)pw * c->h <= (int64_t)ph * c->w) {
        v.w = pw;
        v.h = (int)((int64_t)pw * c->h / c->w);
    }
    else {
        v.h = ph;
        v.w = (int)((int64_t)ph * c->w / c->h);
    }
    v.x = (pw - v.w) / 2;
    v.y = (ph - v.h) / 2;
    SDL_SetRenderDrawColor(H.ren, 0, 0, 0, 255);
    SDL_RenderClear(H.ren);
    SDL_RenderCopy(H.ren, H.tex, NULL, &v);
    SDL_RenderPresent(H.ren);
}

static uint32_t map_key(SDL_Keycode k)
{
    switch (k) {
    case SDLK_UP: return SOUP_UP;
    case SDLK_DOWN: return SOUP_DOWN;
    case SDLK_LEFT: return SOUP_LEFT;
    case SDLK_RIGHT: return SOUP_RIGHT;
    case SDLK_x: return SOUP_A;
    case SDLK_z: return SOUP_B;
    case SDLK_s: return SOUP_X;
    case SDLK_a: return SOUP_Y;
    case SDLK_q: return SOUP_L1;
    case SDLK_w: return SOUP_R1;
    case SDLK_1: return SOUP_L2;
    case SDLK_2: return SOUP_R2;
    case SDLK_RSHIFT: return SOUP_SELECT;
    case SDLK_RETURN: return SOUP_START;
    case SDLK_ESCAPE: return SOUP_MENU;
    default: return 0;
    }
}

/* Headless runs read scripted input from SOUP_SCRIPT: "frame buttonmask" lines. */
static int scripted(uint32_t *held)
{
    static FILE *f;
    static int frame, next_frame = -1;
    static uint32_t next_mask;
    const char *path = getenv("SOUP_SCRIPT");
    if (!path)
        return 1;
    if (!f && !(f = fopen(path, "r")))
        return 0;
    frame++;
    for (;;) {
        if (next_frame < 0 && fscanf(f, "%d %x", &next_frame, &next_mask) != 2)
            return 0; /* script finished: quit */
        if (next_frame > frame)
            return 1;
        *held = next_mask;
        next_frame = -1;
    }
}

int backend_poll_input(uint32_t *held)
{
    if (H.headless)
        return scripted(held);
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT)
            return 0;
        if ((e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) && !e.key.repeat) {
            uint32_t b = map_key(e.key.keysym.sym);
            if (e.type == SDL_KEYDOWN)
                *held |= b;
            else
                *held &= ~b;
        }
    }
    return 1;
}

static void sdl_audio(void *u, Uint8 *stream, int len)
{
    (void)u;
    if (H.paused)
        memset(stream, 0, (size_t)len);
    else
        H.fn(H.user, (int16_t *)stream, len / 4);
}

int backend_audio_start(int rate, soup_audio_fn fn, void *user)
{
    if (H.headless)
        return -1;
    H.fn = fn;
    H.user = user;
    SDL_AudioSpec want = {.freq = rate, .format = AUDIO_S16SYS, .channels = 2, .samples = 1024,
                          .callback = sdl_audio};
    H.audio = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
    if (!H.audio)
        return -1;
    SDL_PauseAudioDevice(H.audio, 0);
    return 0;
}

void backend_audio_stop(void)
{
    if (H.audio)
        SDL_CloseAudioDevice(H.audio);
    H.audio = 0;
}

void backend_audio_pause(int paused) { H.paused = paused; }
