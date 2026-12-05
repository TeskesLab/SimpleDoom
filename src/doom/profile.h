#ifndef SIMPLEDOOM_PROFILE_H
#define SIMPLEDOOM_PROFILE_H

#include <stddef.h>
#include <stdint.h>

#include "air105.h"

static inline uint32_t d177_profile_timer(void)
{
    return TIMM0->TIM[0].CurrentValue;
}

void d177_profile_wad_read(size_t bytes, uint32_t ticks);

#endif
