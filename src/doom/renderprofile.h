#ifndef SIMPLEDOOM_RENDER_PROFILE_H
#define SIMPLEDOOM_RENDER_PROFILE_H

#include <stdint.h>

void d177_render_profile_begin(void);
void d177_render_profile_end(uint32_t frame_ms, uint32_t ticks_per_ms);
void d177_render_profile_nor(uint32_t ticks);
uint32_t d177_render_profile_composite_begin(void);
void d177_render_profile_composite_end(uint32_t start);

#endif
