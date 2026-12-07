# Soup SDK

Native games for the Miyoo Mini and Mini+ running Onion Soup. No emulator and no SDL on the device:
a game built with Soup SDK talks straight to the hardware.

| Part | What the SDK uses on the Miyoo |
| --- | --- |
| CPU | ARM Cortex-A7, built with `-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard`. Memory fills use NEON. |
| Graphics | The SigmaStar **MI_GFX** 2D engine: fills, copies, scaling, alpha blending, color key, mirroring, and the 180° turn for the upside-down panel. The framebuffer `/dev/fb0` is double buffered. |
| Audio | **MI_AO**, 16-bit stereo, on its own thread. |
| Input | `/dev/input/event0` (evdev). |

The SoC has **no GPU** and no OpenGL ES. "OpenGL" builds for the Miyoo run a software renderer.
Using the whole machine means: both CPU cores, NEON, the MI_GFX engine and MI_AO. That is what this SDK exposes.

On a PC the same game builds against SDL2, so you can write and test without a device.

The SDK is self-contained: nothing in this folder depends on the rest of Onion Soup, so the folder can be
handed to game developers on its own. The template game is in the App Store as **Soup Catch**
(`appstore/apps/SoupCatch`, built from `template/`).

## Status

Version 0.1.0. **Not yet tested on a Miyoo.** What has been checked:

- The library and the template build for the Miyoo with the Miyoo toolchain, and the binary links only to
  `libmi_*`, libc, libm, libdl and libpthread (no SDL).
- The CPU paths (clipping, scaling, flips, color key, blending, fills) pass `make test` on a PC.
- The template game runs on a PC.

Not known until it runs on a device: the frame rate, whether MI_GFX color key and alpha blend give the same
picture as the CPU path, and audio through MI_AO under Onion Soup. `SOUP_SOFT=1` forces the CPU path, so the
two can be compared on the device.

## Toolchain

The Miyoo toolchain (GCC 8.3, glibc and the SigmaStar `mi_*` headers and libraries) is the same one Onion Soup
uses. Either:

- Docker: `aemiii91/miyoomini-toolchain:latest`, or
- the tarball: <https://github.com/shauninman/miyoomini-toolchain-buildroot/releases/download/v0.0.3/miyoomini-toolchain.tar.xz>,
  unpacked, with its `bin/` on `PATH`.

The `mi_*` headers belong to SigmaStar and come with the toolchain. They are not part of this SDK.

## Build

```sh
make                      # PC library (needs SDL2 development files)
make test                 # PC tests
make PLATFORM=miyoo       # Miyoo library

cd template
make && ./build/host/game                 # play the template on a PC
make PLATFORM=miyoo package               # dist/SoupCatch/ for /mnt/SDCARD/App/
```

PC keys: arrows, A = X, B = Z, X = S, Y = A, L1 = Q, R1 = W, L2 = 1, R2 = 2, SELECT = right Shift,
START = Enter, MENU = Escape.

## Start a new game

Copy `template/`, change `APP_ID` in its `Makefile` and the files in `package/` (`config.json` is the
Onion Soup app entry). If the copy is not inside the SDK folder, point `SOUP_DIR` at the SDK:
`make SOUP_DIR=/path/to/soup-sdk`.

## The API in short

Everything is in [`include/soup.h`](include/soup.h).

```c
soup_config cfg = { .width = 320, .height = 240, .format = SOUP_RGB565,
                    .fps = 60, .audio_rate = 48000, .audio_cb = my_audio };
soup_init(&cfg);
soup_surface *scr = soup_screen();          // the canvas, 320x240
while (soup_frame()) {                       // shows the last frame, keeps 60 fps, reads buttons
    if (soup_pressed() & SOUP_MENU) break;
    soup_fill(scr, NULL, soup_rgb(scr, 20, 10, 10));                   // MI_GFX
    soup_blit(sprite, NULL, scr, &(soup_rect){x, y, 32, 32},
              SOUP_BLIT_BLEND, 0);                                       // MI_GFX, scales if sizes differ
    soup_text(scr, 4, 4, "SCORE 10", soup_rgb(scr, 255, 255, 255), 1);  // CPU
}
soup_quit();
```

- **Canvas.** Pick any size. `soup_frame()` scales it to the panel with the MI_GFX engine, keeping the aspect
  ratio (640x480 on Mini and Mini+, 750x560 on Mini v4), so a small canvas costs the CPU nothing extra.
  RGB565 moves half as many bytes as ARGB8888 and is the fast choice for the canvas.
- **Surfaces** are allocated in physically contiguous memory (MMA), which the MI_GFX engine can read and write.
  Use ARGB8888 for sprites with soft edges.
- **CPU drawing.** Call `soup_pixels()` before writing pixels yourself. It waits for queued hardware work on
  that surface and handles the cache, so the CPU and the MI_GFX engine never see stale data.
- **Hardware operations are queued.** `soup_fill()` and `soup_blit()` return at once and the CPU keeps working.
  The SDK waits only when it must (before CPU access and before showing a frame).
- **Audio.** The callback fills interleaved stereo `int16_t` frames on the audio thread. Volume belongs to the
  system (Onion Soup's keymon), so the SDK never changes it.
- **Quitting.** MENU is a normal button; the template quits on it. SIGTERM makes `soup_frame()` return 0.

Environment variables on the device: `SOUP_SOFT=1` (CPU path for fill and blit), `SOUP_NO_ROTATE=1`
(panel not upside down). On a PC: `SOUP_HEADLESS=1`, `SOUP_SCRIPT=file` (scripted buttons, lines of
`frame hexmask`), `SOUP_SHOT=file.ppm` (save the last frame), `SOUP_PANEL_V4=1` (750x560).

## Layout

```
include/soup.h        the whole public API
src/soup.c            core: surfaces, clipping, frame pacing, input edges, text
src/soup_soft.c       CPU fill and blit (PC, and fallback on the device)
src/soup_neon.c       NEON fills
src/soup_miyoo.c      Miyoo backend: fb0, MI_SYS, MI_GFX, MI_AO, evdev
src/soup_host.c       PC backend: SDL2
src/soup_font.h       8x12 font, generated from DejaVu Sans Mono by tools/gen_font.py
soup.mk               compiler flags and libraries for games
template/             "Soup Catch", a small game that uses every part of the SDK
tests/                PC tests
```

The built-in font is generated from DejaVu Sans Mono (Bitstream Vera license).
