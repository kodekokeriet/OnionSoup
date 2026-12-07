/* Miyoo Mini / Mini+ backend: framebuffer + MI_GFX + MI_AO + evdev.
 * No SDL. Built with PLATFORM=miyoo. */
#define _GNU_SOURCE
#include "soup_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <mi_ao.h>
#include <mi_gfx.h>
#include <mi_sys.h>

/* --------------------------------------------------------------- state */

static struct {
    int fb_fd, input_fd;
    struct fb_var_screeninfo vinfo;
    uint64_t fb_phys;
    int pages, page; /* 2 = double buffered */
    int page_cleared[2];
    int rotate;      /* panel is mounted upside down: rotate 180 on present */
    int soft;        /* SOUP_SOFT=1: never use MI_GFX for fill/blit */
    MI_U16 fence;
    int fence_valid;
    MI_GFX_ColorFmt_e fb_fmt;
    soup_rect view;  /* where the canvas lands on the panel */
} M;

static volatile sig_atomic_t quit_requested;
static void on_signal(int sig)
{
    (void)sig;
    quit_requested = 1;
}

static MI_GFX_ColorFmt_e fmt_of(const soup_surface *s)
{
    return s->format == SOUP_RGB565 ? E_MI_GFX_FMT_RGB565 : E_MI_GFX_FMT_ARGB8888;
}

static void to_mi_surface(const soup_surface *s, MI_GFX_Surface_t *o)
{
    o->phyAddr = s->phys;
    o->eColorFmt = fmt_of(s);
    o->u32Width = (MI_U32)s->w;
    o->u32Height = (MI_U32)s->h;
    o->u32Stride = (MI_U32)s->pitch;
}

static void to_mi_rect(const soup_rect *r, MI_GFX_Rect_t *o)
{
    o->s32Xpos = r->x;
    o->s32Ypos = r->y;
    o->u32Width = (MI_U32)r->w;
    o->u32Height = (MI_U32)r->h;
}

/* Hardware is about to read (and maybe write) s: push CPU writes to RAM. */
static void hw_touch(soup_surface *s)
{
    if (s->cpu_dirty && s->pixels) {
        MI_SYS_FlushInvCache(s->pixels, s->size);
        s->cpu_dirty = 0;
    }
}

/* --------------------------------------------------------------- init */

int backend_init(const soup_config *cfg, int *panel_w, int *panel_h)
{
    memset(&M, 0, sizeof M);
    M.fb_fd = M.input_fd = -1;
    M.rotate = getenv("SOUP_NO_ROTATE") == NULL;
    M.soft = getenv("SOUP_SOFT") != NULL;

    if (MI_SYS_Init() != MI_SUCCESS) {
        fprintf(stderr, "soup: MI_SYS_Init failed\n");
        return -1;
    }
    if (MI_GFX_Open() != MI_SUCCESS) {
        fprintf(stderr, "soup: MI_GFX_Open failed\n");
        MI_SYS_Exit();
        return -1;
    }

    M.fb_fd = open("/dev/fb0", O_RDWR);
    struct fb_fix_screeninfo finfo;
    if (M.fb_fd < 0 || ioctl(M.fb_fd, FBIOGET_FSCREENINFO, &finfo) < 0 ||
        ioctl(M.fb_fd, FBIOGET_VSCREENINFO, &M.vinfo) < 0) {
        fprintf(stderr, "soup: cannot open /dev/fb0: %s\n", strerror(errno));
        backend_quit();
        return -1;
    }
    M.fb_phys = finfo.smem_start;
    M.fb_fmt = M.vinfo.bits_per_pixel == 16 ? E_MI_GFX_FMT_RGB565 : E_MI_GFX_FMT_ARGB8888;
    M.pages = M.vinfo.yres_virtual >= 2 * M.vinfo.yres &&
                      finfo.smem_len >= 2u * finfo.line_length * M.vinfo.yres
                  ? 2
                  : 1;
    M.page = 0;
    M.vinfo.yoffset = 0;
    ioctl(M.fb_fd, FBIOPUT_VSCREENINFO, &M.vinfo);
    *panel_w = (int)M.vinfo.xres;
    *panel_h = (int)M.vinfo.yres;

    /* fit the canvas on the panel, same aspect ratio, centered */
    int cw = cfg->width > 0 ? cfg->width : *panel_w;
    int ch = cfg->height > 0 ? cfg->height : *panel_h;
    if ((int64_t)*panel_w * ch <= (int64_t)*panel_h * cw) {
        M.view.w = *panel_w;
        M.view.h = (int)((int64_t)*panel_w * ch / cw);
    }
    else {
        M.view.h = *panel_h;
        M.view.w = (int)((int64_t)*panel_h * cw / ch);
    }
    M.view.x = (*panel_w - M.view.w) / 2;
    M.view.y = (*panel_h - M.view.h) / 2;

    M.input_fd = open("/dev/input/event0", O_RDONLY | O_NONBLOCK);
    if (M.input_fd < 0)
        fprintf(stderr, "soup: no input device: %s\n", strerror(errno));

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    fprintf(stderr, "soup: panel %dx%d, %d bpp, %d page(s), canvas %dx%d -> %dx%d\n", *panel_w,
            *panel_h, M.vinfo.bits_per_pixel, M.pages, cw, ch, M.view.w, M.view.h);
    return 0;
}

void backend_quit(void)
{
    backend_sync();
    if (M.fb_fd >= 0) {
        M.vinfo.yoffset = 0;
        ioctl(M.fb_fd, FBIOPAN_DISPLAY, &M.vinfo);
        close(M.fb_fd);
    }
    if (M.input_fd >= 0)
        close(M.input_fd);
    M.fb_fd = M.input_fd = -1;
    MI_GFX_Close();
    MI_SYS_Exit();
}

/* ------------------------------------------------------------ surfaces */

int backend_surface_alloc(soup_surface *s)
{
    MI_PHY phys = 0;
    void *virt = NULL;
    if (MI_SYS_MMA_Alloc(NULL, s->size, &phys) == MI_SUCCESS) {
        /* cached mapping: fast for the CPU, we flush/invalidate around HW use */
        if (MI_SYS_Mmap(phys, s->size, &virt, TRUE) == MI_SUCCESS) {
            s->pixels = virt;
            s->phys = phys;
            return 0;
        }
        MI_SYS_MMA_Free(phys);
    }
    /* out of contiguous memory: CPU-only surface, ops fall back to soft_* */
    fprintf(stderr, "soup: MMA alloc of %u bytes failed, using CPU memory\n", s->size);
    s->pixels = aligned_alloc(16, (s->size + 15) & ~15u);
    s->phys = 0;
    return s->pixels ? 0 : -1;
}

void backend_surface_free(soup_surface *s)
{
    if (s->phys) {
        MI_SYS_Munmap(s->pixels, s->size);
        MI_SYS_MMA_Free(s->phys);
    }
    else
        free(s->pixels);
    s->pixels = NULL;
    s->phys = 0;
}

/* ---------------------------------------------------------- hardware 2D */

void backend_sync(void)
{
    if (M.fence_valid) {
        MI_GFX_WaitAllDone(FALSE, M.fence);
        M.fence_valid = 0;
    }
}

void backend_cpu_access(soup_surface *s)
{
    if (s->hw_pending) {
        backend_sync();
        /* drop stale cache lines so the CPU sees what the engine wrote */
        if (s->phys)
            MI_SYS_FlushInvCache(s->pixels, s->size);
        s->hw_pending = 0;
    }
}

int backend_fill(soup_surface *dst, const soup_rect *r, uint32_t color)
{
    if (M.soft || !dst->phys)
        return -1;
    hw_touch(dst);
    MI_GFX_Surface_t d;
    MI_GFX_Rect_t dr;
    to_mi_surface(dst, &d);
    to_mi_rect(r, &dr);
    /* QuickFill takes the color as ARGB8888 whatever the surface format */
    if (MI_GFX_QuickFill(&d, &dr, soup_to_argb(dst, color), &M.fence) != MI_SUCCESS)
        return -1;
    M.fence_valid = 1;
    dst->hw_pending = 1;
    return 0;
}

int backend_blit(soup_surface *src, const soup_rect *sr, soup_surface *dst, const soup_rect *dr,
                 int flags, uint32_t key)
{
    if (M.soft || !src->phys || !dst->phys)
        return -1;
    if (src == dst)
        return -1; /* overlapping blits are not supported by the engine */
    hw_touch(src);
    hw_touch(dst);

    MI_GFX_Surface_t s, d;
    MI_GFX_Rect_t srect, drect;
    MI_GFX_Opt_t opt;
    to_mi_surface(src, &s);
    to_mi_surface(dst, &d);
    to_mi_rect(sr, &srect);
    to_mi_rect(dr, &drect);
    memset(&opt, 0, sizeof opt);
    opt.eSrcDfbBldOp = E_MI_GFX_DFB_BLD_ONE;
    opt.eDstDfbBldOp = E_MI_GFX_DFB_BLD_ZERO;
    if (flags & SOUP_BLIT_BLEND) {
        opt.eDFBBlendFlag |= E_MI_GFX_DFB_BLEND_ALPHACHANNEL;
        opt.eSrcDfbBldOp = E_MI_GFX_DFB_BLD_SRCALPHA;
        opt.eDstDfbBldOp = E_MI_GFX_DFB_BLD_INVSRCALPHA;
    }
    if (flags & SOUP_BLIT_COLORKEY) {
        uint32_t k = soup_to_argb(src, key);
        opt.stSrcColorKeyInfo.bEnColorKey = TRUE;
        opt.stSrcColorKeyInfo.eCKeyOp = E_MI_GFX_RGB_OP_EQUAL;
        opt.stSrcColorKeyInfo.eCKeyFmt = fmt_of(src);
        opt.stSrcColorKeyInfo.stCKeyVal.u32ColorStart = k;
        opt.stSrcColorKeyInfo.stCKeyVal.u32ColorEnd = k;
        opt.eDFBBlendFlag |= E_MI_GFX_DFB_BLEND_SRC_COLORKEY;
    }
    int fx = (flags & SOUP_BLIT_FLIP_X) != 0, fy = (flags & SOUP_BLIT_FLIP_Y) != 0;
    opt.eMirror = fx && fy ? E_MI_GFX_MIRROR_BOTH
                  : fx     ? E_MI_GFX_MIRROR_HORIZONTAL
                  : fy     ? E_MI_GFX_MIRROR_VERTICAL
                           : E_MI_GFX_MIRROR_NONE;
    opt.eRotate = E_MI_GFX_ROTATE_0;
    if (MI_GFX_BitBlit(&s, &srect, &d, &drect, &opt, &M.fence) != MI_SUCCESS)
        return -1;
    M.fence_valid = 1;
    dst->hw_pending = 1;
    return 0;
}

/* -------------------------------------------------------------- present */

void backend_present(soup_surface *c)
{
    int page = M.pages == 2 ? M.page ^ 1 : 0;
    MI_GFX_Surface_t fb = {
        .phyAddr = M.fb_phys + (uint64_t)page * M.vinfo.yres * M.vinfo.xres_virtual *
                                   (M.vinfo.bits_per_pixel / 8),
        .eColorFmt = M.fb_fmt,
        .u32Width = M.vinfo.xres,
        .u32Height = M.vinfo.yres,
        .u32Stride = M.vinfo.xres_virtual * (M.vinfo.bits_per_pixel / 8),
    };

    /* letterbox borders: clear each page once */
    if (!M.page_cleared[page] && (M.view.w != (int)M.vinfo.xres || M.view.h != (int)M.vinfo.yres)) {
        MI_GFX_Rect_t all = {0, 0, M.vinfo.xres, M.vinfo.yres};
        MI_GFX_QuickFill(&fb, &all, 0xff000000u, &M.fence);
        M.fence_valid = 1;
    }
    M.page_cleared[page] = 1;

    soup_rect view = M.view;
    if (M.rotate) { /* 180 degrees: mirror the position as well */
        view.x = (int)M.vinfo.xres - M.view.x - M.view.w;
        view.y = (int)M.vinfo.yres - M.view.y - M.view.h;
    }

    if (c->phys) {
        hw_touch(c);
        MI_GFX_Surface_t s;
        MI_GFX_Rect_t sr = {0, 0, (MI_U32)c->w, (MI_U32)c->h}, dr;
        MI_GFX_Opt_t opt;
        to_mi_surface(c, &s);
        to_mi_rect(&view, &dr);
        memset(&opt, 0, sizeof opt);
        opt.eSrcDfbBldOp = E_MI_GFX_DFB_BLD_ONE;
        opt.eRotate = M.rotate ? E_MI_GFX_ROTATE_180 : E_MI_GFX_ROTATE_0;
        if (MI_GFX_BitBlit(&s, &sr, &fb, &dr, &opt, &M.fence) == MI_SUCCESS)
            M.fence_valid = 1;
        else
            fprintf(stderr, "soup: present blit failed\n");
    }
    else {
        static int warned;
        if (!warned++)
            fprintf(stderr, "soup: canvas is not in MMA memory, nothing can be shown\n");
    }
    backend_sync();

    if (M.pages == 2) {
        M.page = page;
        M.vinfo.yoffset = (uint32_t)page * M.vinfo.yres;
        ioctl(M.fb_fd, FBIOPAN_DISPLAY, &M.vinfo);
    }
}

/* ---------------------------------------------------------------- input */

static uint32_t map_key(int code)
{
    switch (code) {
    case KEY_UP: return SOUP_UP;
    case KEY_DOWN: return SOUP_DOWN;
    case KEY_LEFT: return SOUP_LEFT;
    case KEY_RIGHT: return SOUP_RIGHT;
    case KEY_SPACE: return SOUP_A;
    case KEY_LEFTCTRL: return SOUP_B;
    case KEY_LEFTSHIFT: return SOUP_X;
    case KEY_LEFTALT: return SOUP_Y;
    case KEY_E: return SOUP_L1;
    case KEY_T: return SOUP_R1;
    case KEY_TAB: return SOUP_L2;
    case KEY_BACKSPACE: return SOUP_R2;
    case KEY_RIGHTCTRL: return SOUP_SELECT;
    case KEY_ENTER: return SOUP_START;
    case KEY_ESC: return SOUP_MENU;
    default: return 0;
    }
}

int backend_poll_input(uint32_t *held)
{
    struct input_event ev;
    if (M.input_fd >= 0) {
        while (read(M.input_fd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
            if (ev.type != EV_KEY || ev.value == 2) /* 2 = autorepeat */
                continue;
            uint32_t b = map_key(ev.code);
            if (ev.value)
                *held |= b;
            else
                *held &= ~b;
        }
    }
    return !quit_requested;
}

/* ---------------------------------------------------------------- audio */

#define AUDIO_FRAMES 1024 /* per period; ~21 ms at 48 kHz */

static struct {
    pthread_t thread;
    volatile int running, paused;
    int rate;
    soup_audio_fn fn;
    void *user;
    MI_AUDIO_Attr_t attr;
} A;

static void *audio_thread(void *arg)
{
    (void)arg;
    static int16_t buf[AUDIO_FRAMES * 2];
    while (A.running) {
        if (A.paused)
            memset(buf, 0, sizeof buf);
        else
            A.fn(A.user, buf, AUDIO_FRAMES);
        MI_AUDIO_Frame_t f;
        memset(&f, 0, sizeof f);
        f.eBitwidth = A.attr.eBitwidth;
        f.eSoundmode = A.attr.eSoundmode;
        f.u32Len = sizeof buf;
        f.apVirAddr[0] = buf;
        /* queue is full -> wait a little and try the same period again */
        while (A.running && MI_AO_SendFrame(0, 0, &f, 1) != MI_SUCCESS)
            usleep(2000);
    }
    return NULL;
}

int backend_audio_start(int rate, soup_audio_fn fn, void *user)
{
    memset(&A, 0, sizeof A);
    A.rate = rate;
    A.fn = fn;
    A.user = user;
    A.attr.eSamplerate = (MI_AUDIO_SampleRate_e)rate;
    A.attr.eBitwidth = E_MI_AUDIO_BIT_WIDTH_16;
    A.attr.eWorkmode = E_MI_AUDIO_MODE_I2S_MASTER;
    A.attr.eSoundmode = E_MI_AUDIO_SOUND_MODE_STEREO;
    A.attr.u32FrmNum = 6;
    A.attr.u32PtNumPerFrm = AUDIO_FRAMES;
    A.attr.u32ChnCnt = 2;
    /* Volume is left alone: Onion Soup's keymon owns it. */
    if (MI_AO_SetPubAttr(0, &A.attr) != MI_SUCCESS || MI_AO_Enable(0) != MI_SUCCESS ||
        MI_AO_EnableChn(0, 0) != MI_SUCCESS) {
        fprintf(stderr, "soup: MI_AO setup failed\n");
        return -1;
    }
    MI_SYS_ChnPort_t port = {.eModId = E_MI_MODULE_ID_AO, .u32DevId = 0, .u32ChnId = 0,
                             .u32PortId = 0};
    MI_SYS_SetChnOutputPortDepth(&port, 12, 13);
    A.running = 1;
    if (pthread_create(&A.thread, NULL, audio_thread, NULL) != 0) {
        A.running = 0;
        MI_AO_DisableChn(0, 0);
        MI_AO_Disable(0);
        return -1;
    }
    return 0;
}

void backend_audio_stop(void)
{
    if (!A.running)
        return;
    A.running = 0;
    pthread_join(A.thread, NULL);
    MI_AO_DisableChn(0, 0);
    MI_AO_Disable(0);
}

void backend_audio_pause(int paused) { A.paused = paused; }
