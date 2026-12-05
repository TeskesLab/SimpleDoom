#ifdef SIMPLEDOOM_RENDER_PROFILE
#include "renderprofile.h"

#include <stdbool.h>
#include <stdio.h>

#include "doomstat.h"
#include "profile.h"
#include "r_main.h"

/* Include WAD calls in their enclosing phase, then subtract actual NOR
 * wait and composite builds so the reported CPU bins do not overlap. */
enum render_phase { OUTSIDE, VIEW_SETUP, BSP, PLANES, MASKED, PHASES };

static struct render_frame {
    uint32_t phase[PHASES], nor, composite, composite_count, ms;
    int tic;
} frame, slowest;

static enum render_phase phase;
static bool active, building;
static int report_at;

void d177_render_profile_begin(void)
{
    active = gamestate == GS_LEVEL && demoplayback && gameepisode == 1 && gamemap == 5
          && leveltime >= 1680 && leveltime < 1900;
    if (active)
        frame = (struct render_frame){.phase = {0}};
    else {
        report_at = 0;
        slowest.ms = 0;
    }
}

void d177_render_profile_nor(uint32_t ticks)
{
    if (!active)
        return;
    frame.nor += ticks;
    if (building)
        frame.composite -= ticks;
    else if (phase >= BSP)
        frame.phase[phase] -= ticks;
}

uint32_t d177_render_profile_composite_begin(void)
{
    if (!active)
        return 0;
    building = true;
    ++frame.composite_count;
    return d177_profile_timer();
}

void d177_render_profile_composite_end(uint32_t start)
{
    if (!active)
        return;
    const uint32_t elapsed = start - d177_profile_timer();
    building = false;
    frame.composite += elapsed;
    if (phase >= BSP)
        frame.phase[phase] -= elapsed;
}

void __real_R_RenderPlayerView(player_t *player);
void __wrap_R_RenderPlayerView(player_t *player)
{
    if (!active) {
        __real_R_RenderPlayerView(player);
        return;
    }
    const uint32_t nor_before = frame.nor;
    const uint32_t composite_before = frame.composite;
    phase = VIEW_SETUP;
    const uint32_t start = d177_profile_timer();
    __real_R_RenderPlayerView(player);
    frame.phase[VIEW_SETUP] += start - d177_profile_timer();
    frame.phase[VIEW_SETUP] -= frame.phase[BSP] + frame.phase[PLANES] + frame.phase[MASKED]
                              + (frame.composite - composite_before) + (frame.nor - nor_before);
    phase = OUTSIDE;
}

/* These calls originate in R_RenderPlayerView; recursive BSP calls are
 * internal to r_bsp.c and stay within the outer measurement. */
#define TIME_PHASE(symbol, bin, type, args)              \
    void __real_##symbol type;                         \
    void __wrap_##symbol type                          \
    {                                                  \
        if (!active) {                                 \
            __real_##symbol args;                      \
            return;                                    \
        }                                              \
        const enum render_phase previous = phase;      \
        phase = bin;                                   \
        const uint32_t start = d177_profile_timer();   \
        __real_##symbol args;                          \
        frame.phase[bin] += start - d177_profile_timer(); \
        phase = previous;                              \
    }

TIME_PHASE(R_RenderBSPNode, BSP, (int node), (node))
TIME_PHASE(R_DrawPlanes, PLANES, (void), ())
TIME_PHASE(R_DrawMasked, MASKED, (void), ())

void d177_render_profile_end(uint32_t frame_ms, uint32_t ticks_per_ms)
{
    if (!active)
        return;
    if (!report_at)
        report_at = leveltime + 30;
    if (frame_ms > slowest.ms) {
        frame.ms = frame_ms;
        frame.tic = leveltime;
        slowest = frame;
    }
    if (leveltime < report_at)
        return;
    printf("render tic=%d frame_ms=%lu nor_ms=%lu composite_ms=%lu builds=%lu "
           "bsp_ms=%lu planes_ms=%lu masked_ms=%lu setup_ms=%lu\r\n",
           slowest.tic, (unsigned long)slowest.ms,
           (unsigned long)(slowest.nor / ticks_per_ms),
           (unsigned long)(slowest.composite / ticks_per_ms),
           (unsigned long)slowest.composite_count,
           (unsigned long)(slowest.phase[BSP] / ticks_per_ms),
           (unsigned long)(slowest.phase[PLANES] / ticks_per_ms),
           (unsigned long)(slowest.phase[MASKED] / ticks_per_ms),
           (unsigned long)(slowest.phase[VIEW_SETUP] / ticks_per_ms));
    slowest.ms = 0;
    report_at = leveltime + 30;
}
#endif
