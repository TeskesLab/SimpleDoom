#ifdef SIMPLEDOOM_WAD_TRACE
#include "wadtrace.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "doomstat.h"
#include "w_wad.h"
#include "z_zone.h"

extern byte **texturecomposite;
extern int numtextures;

#define TRACE_LUMPS 2048
#define TRACE_TOP 8

static struct lump_trace {
    uint16_t epoch, reads, purges;
} lumps[TRACE_LUMPS];

static struct frame_trace {
    unsigned reads, bytes, distinct, repeat_bytes;
    unsigned lump_purges, lump_purge_bytes;
    unsigned composites, composite_reads, composite_bytes, composite_purges, composite_purge_bytes;
    unsigned other_purges, other_purge_bytes;
    int building;
} frame;

static uint16_t epoch;
static int enabled;
static unsigned reports;

void d177_wad_trace_begin(void)
{
    enabled = gamestate == GS_LEVEL && demoplayback && gameepisode == 1 && gamemap == 5
           && numlumps <= TRACE_LUMPS;
    if (!enabled) {
        reports = 0;
        return;
    }
    frame = (struct frame_trace){0};
    if (++epoch == 0) {
        memset(lumps, 0, sizeof(lumps));
        ++epoch;
    }
}

static struct lump_trace *current_lump(unsigned id)
{
    struct lump_trace *lump = &lumps[id];
    if (lump->epoch != epoch)
        *lump = (struct lump_trace){.epoch = epoch};
    return lump;
}

void d177_wad_trace_lump(unsigned id)
{
    if (!enabled || !lumpinfo[id].size)
        return;
    const unsigned size = lumpinfo[id].size;
    ++frame.reads;
    frame.bytes += size;
    if (current_lump(id)->reads++)
        frame.repeat_bytes += size;
    else
        ++frame.distinct;
    if (frame.building) {
        ++frame.composite_reads;
        frame.composite_bytes += size;
    }
}

void d177_wad_trace_composite(int building)
{
    if (!enabled)
        return;
    frame.building = building;
    frame.composites += building != 0;
}

void d177_wad_trace_purge(void **owner, unsigned bytes)
{
    if (!enabled)
        return;
    const uintptr_t addr = (uintptr_t)owner;
    const uintptr_t lump_base = (uintptr_t)lumpinfo + offsetof(lumpinfo_t, cache);
    if (addr >= lump_base && addr - lump_base < numlumps * sizeof(*lumpinfo)
        && (addr - lump_base) % sizeof(*lumpinfo) == 0) {
        ++current_lump((addr - lump_base) / sizeof(*lumpinfo))->purges;
        ++frame.lump_purges;
        frame.lump_purge_bytes += bytes;
    } else if (addr >= (uintptr_t)texturecomposite
               && addr - (uintptr_t)texturecomposite < (unsigned)numtextures * sizeof(*texturecomposite)) {
        ++frame.composite_purges;
        frame.composite_purge_bytes += bytes;
    } else {
        ++frame.other_purges;
        frame.other_purge_bytes += bytes;
    }
}

void d177_wad_trace_end(unsigned frame_ms, unsigned wad_ms)
{
    static const unsigned tiers[] = {256 * 1024, 1024 * 1024, 2 * 1024 * 1024};
    if (!enabled || reports == sizeof(tiers) / sizeof(*tiers) || frame.bytes < tiers[reports])
        return;
    const unsigned sample = ++reports;
    printf("wadtrace sample=%u leveltic=%d frame_ms=%u wad_ms=%u reads=%u bytes=%u distinct=%u repeat_bytes=%u "
           "lump_purges=%u lump_purge_bytes=%u composites=%u composite_reads=%u composite_bytes=%u "
           "composite_purges=%u composite_purge_bytes=%u other_purges=%u other_purge_bytes=%u zone_reclaimable=%d\r\n",
           sample, leveltime, frame_ms, wad_ms, frame.reads, frame.bytes, frame.distinct, frame.repeat_bytes,
           frame.lump_purges, frame.lump_purge_bytes, frame.composites, frame.composite_reads,
           frame.composite_bytes, frame.composite_purges, frame.composite_purge_bytes,
           frame.other_purges, frame.other_purge_bytes, Z_FreeMemory());

    /* Rank by bytes read, without sorting or modifying the live counters. */
    unsigned ceiling_bytes = UINT32_MAX;
    unsigned ceiling_id = 0;
    for (unsigned rank = 0; rank < TRACE_TOP; ++rank) {
        unsigned best = 0, best_bytes = 0;
        for (unsigned id = 0; id < numlumps; ++id) {
            if (lumps[id].epoch != epoch)
                continue;
            const unsigned bytes = lumps[id].reads * (unsigned)lumpinfo[id].size;
            if (bytes <= best_bytes || bytes > ceiling_bytes || (bytes == ceiling_bytes && id <= ceiling_id))
                continue;
            best = id;
            best_bytes = bytes;
        }
        if (!best_bytes)
            break;
        printf("wadlump sample=%u rank=%u id=%u name=%.8s size=%d reads=%u purges=%u bytes=%u\r\n",
               sample, rank + 1, best, lumpinfo[best].name, lumpinfo[best].size,
               (unsigned)lumps[best].reads, (unsigned)lumps[best].purges, best_bytes);
        ceiling_bytes = best_bytes;
        ceiling_id = best;
    }
}
#endif
