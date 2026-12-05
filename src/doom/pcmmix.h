#ifndef SIMPLEDOOM_PCM_MIX_H
#define SIMPLEDOOM_PCM_MIX_H

#include <stdint.h>

enum { PCM_SAMPLE_HZ = 22050, PCM_PHASE_ONE = 1u << 16 };

static inline uint32_t pcm_step(unsigned rate)
{
    return (rate * (uint32_t)PCM_PHASE_ONE + PCM_SAMPLE_HZ / 2) / PCM_SAMPLE_HZ;
}

static inline unsigned pcm_high_ticks(unsigned period, unsigned amplitude,
                                      int effect_sample, unsigned effect_volume, int music_sample)
{
    /* Keep the existing effect gain. Limit only peaks of the combined mix. */
    int mixed = effect_sample * (int)effect_volume * 3 / 512 + music_sample;
    mixed = mixed > 127 ? 127 : mixed < -127 ? -127 : mixed;
    return period / 2 + mixed * (int)amplitude / 128;
}

#endif
