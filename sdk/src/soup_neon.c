/* Memory fills with ARM NEON (128-bit stores). Plain C elsewhere. */
#include "soup_internal.h"

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>

void soup_fill16(uint16_t *d, uint16_t v, int n)
{
    while (n > 0 && ((uintptr_t)d & 15)) {
        *d++ = v;
        n--;
    }
    uint16x8_t q = vdupq_n_u16(v);
    for (; n >= 32; n -= 32, d += 32) {
        vst1q_u16(d, q);
        vst1q_u16(d + 8, q);
        vst1q_u16(d + 16, q);
        vst1q_u16(d + 24, q);
    }
    for (; n >= 8; n -= 8, d += 8)
        vst1q_u16(d, q);
    while (n-- > 0)
        *d++ = v;
}

void soup_fill32(uint32_t *d, uint32_t v, int n)
{
    while (n > 0 && ((uintptr_t)d & 15)) {
        *d++ = v;
        n--;
    }
    uint32x4_t q = vdupq_n_u32(v);
    for (; n >= 16; n -= 16, d += 16) {
        vst1q_u32(d, q);
        vst1q_u32(d + 4, q);
        vst1q_u32(d + 8, q);
        vst1q_u32(d + 12, q);
    }
    for (; n >= 4; n -= 4, d += 4)
        vst1q_u32(d, q);
    while (n-- > 0)
        *d++ = v;
}

#else

void soup_fill16(uint16_t *d, uint16_t v, int n)
{
    while (n-- > 0)
        *d++ = v;
}

void soup_fill32(uint32_t *d, uint32_t v, int n)
{
    while (n-- > 0)
        *d++ = v;
}

#endif
