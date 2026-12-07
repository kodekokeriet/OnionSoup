/* Internal: shared between the core and the platform backends. */
#ifndef SOUP_INTERNAL_H
#define SOUP_INTERNAL_H

#include "soup.h"
#include <stddef.h>

struct soup_surface {
    int w, h, pitch, format, bpp;
    uint8_t *pixels;
    uint64_t phys;   /* physical address (Miyoo), 0 = CPU-only memory */
    uint32_t size;   /* bytes */
    int cpu_dirty;   /* CPU wrote since last cache flush */
    int hw_pending;  /* hardware may still write it */
    int borrowed;    /* memory not owned by the surface */
};

/* Backend: implemented once per platform (soup_miyoo.c, soup_host.c). */
int backend_init(const soup_config *cfg, int *panel_w, int *panel_h);
void backend_quit(void);
int backend_surface_alloc(soup_surface *s); /* sets pixels/phys */
void backend_surface_free(soup_surface *s);
/* Hardware ops return 0 when done in hardware, -1 to fall back to the CPU. */
int backend_fill(soup_surface *dst, const soup_rect *r, uint32_t color);
int backend_blit(soup_surface *src, const soup_rect *sr, soup_surface *dst, const soup_rect *dr,
                 int flags, uint32_t key);
void backend_sync(void);                     /* wait for queued hardware work */
void backend_cpu_access(soup_surface *s);    /* make memory coherent for the CPU */
void backend_present(soup_surface *canvas);  /* scale + show */
int backend_poll_input(uint32_t *held);      /* returns 0 on quit request */
int backend_audio_start(int rate, soup_audio_fn fn, void *user);
void backend_audio_stop(void);
void backend_audio_pause(int paused);

/* CPU fallbacks (soup_soft.c), also the reference for the hardware ops. */
void soft_fill(soup_surface *dst, const soup_rect *r, uint32_t color);
void soft_blit(soup_surface *src, const soup_rect *sr, soup_surface *dst, const soup_rect *dr,
               int flags, uint32_t key);
uint32_t soup_to_argb(const soup_surface *s, uint32_t color);
uint32_t soup_from_argb(const soup_surface *s, uint32_t argb);

/* Clip a rect to a surface. Returns 0 if nothing is left. */
int soup_clip(const soup_surface *s, const soup_rect *in, soup_rect *out);

/* NEON-accelerated memory fills (soup_neon.c). */
void soup_fill16(uint16_t *dst, uint16_t v, int n);
void soup_fill32(uint32_t *dst, uint32_t v, int n);

#endif
