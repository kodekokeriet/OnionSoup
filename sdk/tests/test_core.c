/* Host tests for the CPU paths: clipping, scaling, flips, colorkey, blend.
 * Run: make test */
#include <stdio.h>
#include <stdlib.h>
#include "soup.h"

static int fails;
#define CHECK(c, ...)                                                                              \
    do {                                                                                           \
        if (!(c)) {                                                                                \
            fails++;                                                                               \
            printf("FAIL %s:%d ", __FILE__, __LINE__);                                             \
            printf(__VA_ARGS__);                                                                   \
            printf("\n");                                                                          \
        }                                                                                          \
    } while (0)

static uint32_t px(soup_surface *s, int x, int y)
{
    uint8_t *p = soup_pixels(s);
    p += y * soup_surface_pitch(s);
    return soup_surface_format(s) == SOUP_RGB565 ? ((uint16_t *)p)[x] : ((uint32_t *)p)[x];
}

int main(void)
{
    soup_config cfg = {.width = 64, .height = 48, .format = SOUP_ARGB8888};
    CHECK(soup_init(&cfg) == 0, "init");
    soup_surface *scr = soup_screen();

    /* 4x4 source with unique colors */
    soup_surface *src = soup_surface_new(4, 4, SOUP_ARGB8888);
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++)
            ((uint32_t *)((uint8_t *)soup_pixels(src) + y * soup_surface_pitch(src)))[x] =
                0xff000000u | (uint32_t)(x * 16 + y);

    /* 2x scale */
    soup_clear(scr, 0);
    soup_blit(src, NULL, scr, &(soup_rect){10, 10, 8, 8}, 0, 0);
    CHECK(px(scr, 10, 10) == 0xff000000u, "scale tl");
    CHECK(px(scr, 17, 17) == 0xff000033u, "scale br %08x", px(scr, 17, 17));
    CHECK(px(scr, 12, 10) == 0xff000010u, "scale x step %08x", px(scr, 12, 10));

    /* clipped on the left: visible part must equal the unclipped one */
    soup_clear(scr, 0);
    soup_blit(src, NULL, scr, &(soup_rect){-4, 0, 8, 8}, 0, 0);
    CHECK(px(scr, 0, 0) == 0xff000020u, "clip left %08x", px(scr, 0, 0));
    CHECK(px(scr, 3, 7) == 0xff000033u, "clip left br %08x", px(scr, 3, 7));

    /* flip x + clip left: left cut removes the source's right side */
    soup_clear(scr, 0);
    soup_blit(src, NULL, scr, &(soup_rect){-2, 0, 4, 4}, SOUP_BLIT_FLIP_X, 0);
    CHECK(px(scr, 0, 0) == 0xff000010u, "flip clip %08x", px(scr, 0, 0));
    CHECK(px(scr, 1, 0) == 0xff000000u, "flip clip 2 %08x", px(scr, 1, 0));

    /* colorkey */
    soup_clear(scr, 0xff00ff00u);
    soup_blit(src, &(soup_rect){0, 0, 1, 1}, scr, &(soup_rect){0, 0, 1, 1}, SOUP_BLIT_COLORKEY,
              0xff000000u);
    CHECK(px(scr, 0, 0) == 0xff00ff00u, "colorkey");

    /* 50% blend of white over black */
    soup_surface *half = soup_surface_new(1, 1, SOUP_ARGB8888);
    *(uint32_t *)soup_pixels(half) = 0x80ffffffu;
    soup_clear(scr, 0xff000000u);
    soup_blit(half, NULL, scr, &(soup_rect){5, 5, 1, 1}, SOUP_BLIT_BLEND, 0);
    uint32_t b = px(scr, 5, 5) & 0xff;
    CHECK(b >= 126 && b <= 129, "blend %u", b);

    /* RGB565 round trip and fill */
    soup_surface *s16 = soup_surface_new(10, 10, SOUP_RGB565);
    soup_fill(s16, &(soup_rect){-5, -5, 8, 8}, soup_rgb(s16, 255, 0, 0));
    CHECK(px(s16, 2, 2) == 0xf800, "fill565 %04x", px(s16, 2, 2));
    CHECK(px(s16, 3, 3) == 0, "fill565 clip");

    soup_surface_free(src);
    soup_surface_free(half);
    soup_surface_free(s16);
    soup_quit();
    printf(fails ? "%d test(s) failed\n" : "all tests passed\n", fails);
    return fails != 0;
}
