/*
 * Soup SDK template: "Soup Catch".
 * Move the bowl with LEFT/RIGHT, catch the falling vegetables, avoid the
 * bones. START pauses, MENU quits.
 *
 * Copy this folder to start a new game. It shows every part of the SDK:
 *   - a 320x240 RGB565 canvas, scaled to the panel by the MI_GFX engine
 *   - sprites in ARGB8888 surfaces, drawn with hardware alpha blending
 *   - hardware rectangle fills for the background
 *   - CPU text with the built-in font
 *   - button input and a small synthesizer on the audio thread
 */
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

#include "soup.h"

#define W 320
#define H 240
#define RATE 48000
#define MAX_ITEMS 16

/* ------------------------------------------------------------- sound */

/* The game thread only writes these two atomics; the audio thread owns the rest. */
static atomic_int snd_request; /* frequency in Hz of the next blip, 0 = none */
static atomic_int snd_length;  /* in samples */

static void audio(void *user, int16_t *out, int frames)
{
    static float phase, freq;
    static int left;
    (void)user;
    int req = atomic_exchange(&snd_request, 0);
    if (req) {
        freq = (float)req;
        left = atomic_load(&snd_length);
    }
    for (int i = 0; i < frames; i++) {
        int16_t v = 0;
        if (left > 0) {
            phase += freq / RATE;
            if (phase >= 1.0f)
                phase -= 1.0f;
            float env = (float)left / 6000.0f;
            if (env > 1.0f)
                env = 1.0f;
            v = (int16_t)((phase < 0.5f ? 1 : -1) * 3000 * env); /* square wave */
            left--;
            freq *= 1.00002f; /* slight upward slide */
        }
        out[2 * i] = out[2 * i + 1] = v;
    }
}

static void blip(int hz, int ms)
{
    atomic_store(&snd_length, RATE * ms / 1000);
    atomic_store(&snd_request, hz);
}

/* ----------------------------------------------------------- sprites */

/* Draw a soft-edged circle into an ARGB8888 sprite (done once, on the CPU). */
static soup_surface *make_ball(int size, int r, int g, int b)
{
    soup_surface *s = soup_surface_new(size, size, SOUP_ARGB8888);
    uint8_t *p = soup_pixels(s);
    float c = (size - 1) / 2.0f, rad = size / 2.0f;
    for (int y = 0; y < size; y++) {
        uint32_t *row = (uint32_t *)(p + y * soup_surface_pitch(s));
        for (int x = 0; x < size; x++) {
            float d = sqrtf((x - c) * (x - c) + (y - c) * (y - c));
            float a = rad - d; /* 1 px antialiased edge */
            a = a < 0 ? 0 : a > 1 ? 1 : a;
            float shade = 1.0f - 0.35f * (x + y) / (2.0f * size); /* light from top-left */
            row[x] = soup_rgba(s, (int)(r * shade), (int)(g * shade), (int)(b * shade),
                               (int)(a * 255));
        }
    }
    return s;
}

static soup_surface *make_bowl(void)
{
    soup_surface *s = soup_surface_new(48, 20, SOUP_ARGB8888);
    uint8_t *p = soup_pixels(s);
    for (int y = 0; y < 20; y++) {
        uint32_t *row = (uint32_t *)(p + y * soup_surface_pitch(s));
        float half = 24.0f * sqrtf(1.0f - (y / 20.0f) * (y / 20.0f)); /* half ellipse */
        for (int x = 0; x < 48; x++) {
            float dx = fabsf(x - 23.5f);
            float a = half - dx;
            a = a < 0 ? 0 : a > 1 ? 1 : a;
            int rim = y < 3;
            row[x] = soup_rgba(s, rim ? 255 : 220, rim ? 190 : 120, rim ? 120 : 60, (int)(a * 255));
        }
    }
    return s;
}

/* ------------------------------------------------------------- game */

typedef struct {
    float x, y, vy;
    int kind; /* 0..2 vegetables, 3 = bone */
    int live;
} item;

int main(void)
{
    soup_config cfg = {
        .width = W,
        .height = H,
        .format = SOUP_RGB565,
        .fps = 60,
        .audio_rate = RATE,
        .audio_cb = audio,
        .title = "Soup Catch",
    };
    if (soup_init(&cfg) != 0)
        return 1;
    soup_surface *scr = soup_screen();

    soup_surface *spr[4] = {
        make_ball(16, 240, 140, 60),  /* carrot */
        make_ball(16, 230, 220, 200), /* onion */
        make_ball(16, 90, 200, 80),   /* pea */
        make_ball(16, 120, 110, 120), /* bone (grey) */
    };
    soup_surface *bowl = make_bowl();

    uint32_t sky = soup_rgb(scr, 40, 26, 22), floor = soup_rgb(scr, 70, 44, 32);
    uint32_t text = soup_rgb(scr, 255, 200, 150), dim = soup_rgb(scr, 160, 120, 100);

    item items[MAX_ITEMS] = {0};
    float bx = W / 2.0f, spawn = 0;
    int score = 0, lives = 3, paused = 0, over = 0;
    unsigned seed = 12345;
    float fps_avg = 60;
    char buf[64];

    while (soup_frame()) {
        uint32_t pr = soup_pressed(), held = soup_held();
        float dt = soup_dt();
        fps_avg += (1.0f / dt - fps_avg) * 0.05f;

        if (pr & SOUP_MENU)
            break;
        if (pr & SOUP_START) {
            if (over) { /* restart */
                score = 0;
                lives = 3;
                over = 0;
                for (int i = 0; i < MAX_ITEMS; i++)
                    items[i].live = 0;
            }
            else {
                paused = !paused;
                soup_audio_pause(paused);
            }
        }

        if (!paused && !over) {
            if (held & SOUP_LEFT)
                bx -= 200 * dt;
            if (held & SOUP_RIGHT)
                bx += 200 * dt;
            bx = bx < 24 ? 24 : bx > W - 24 ? W - 24 : bx;

            spawn -= dt;
            if (spawn <= 0) {
                spawn = 0.9f - (score > 40 ? 0.5f : score * 0.0125f);
                for (int i = 0; i < MAX_ITEMS; i++)
                    if (!items[i].live) {
                        seed = seed * 1103515245u + 12345u;
                        items[i] = (item){16.0f + (seed >> 8) % (W - 32), -16, 60 + score * 2.0f,
                                          (int)((seed >> 20) % 5) == 0 ? 3 : (int)((seed >> 16) % 3),
                                          1};
                        break;
                    }
            }
            for (int i = 0; i < MAX_ITEMS; i++) {
                item *it = &items[i];
                if (!it->live)
                    continue;
                it->y += it->vy * dt;
                if (it->y > H - 44 && it->y < H - 24 && fabsf(it->x - bx) < 28) {
                    it->live = 0;
                    if (it->kind == 3) {
                        blip(110, 300);
                        if (--lives == 0)
                            over = 1;
                    }
                    else {
                        score++;
                        blip(660 + 110 * it->kind, 90);
                    }
                }
                else if (it->y > H)
                    it->live = 0;
            }
        }

        /* --- draw: hardware fills and blits, CPU text on top --- */
        soup_fill(scr, NULL, sky);
        soup_fill(scr, &(soup_rect){0, H - 20, W, 20}, floor);
        for (int i = 0; i < MAX_ITEMS; i++)
            if (items[i].live)
                soup_blit(spr[items[i].kind], NULL, scr,
                          &(soup_rect){(int)items[i].x - 8, (int)items[i].y - 8, 16, 16},
                          SOUP_BLIT_BLEND, 0);
        soup_blit(bowl, NULL, scr, &(soup_rect){(int)bx - 24, H - 40, 48, 20}, SOUP_BLIT_BLEND, 0);

        snprintf(buf, sizeof buf, "SCORE %d", score);
        soup_text(scr, 6, 4, buf, text, 1);
        snprintf(buf, sizeof buf, "LIVES %d", lives);
        soup_text(scr, W - 6 - 8 * 7, 4, buf, text, 1);
        snprintf(buf, sizeof buf, "%2.0f FPS", fps_avg);
        soup_text(scr, 6, H - 16, buf, dim, 1);
        if (paused)
            soup_text(scr, W / 2 - 48, H / 2 - 12, "PAUSED", text, 2);
        if (over) {
            soup_text(scr, W / 2 - 72, H / 2 - 24, "GAME OVER", text, 2);
            soup_text(scr, W / 2 - 76, H / 2 + 4, "START to play again", dim, 1);
        }
    }

    for (int i = 0; i < 4; i++)
        soup_surface_free(spr[i]);
    soup_surface_free(bowl);
    soup_quit();
    return 0;
}
