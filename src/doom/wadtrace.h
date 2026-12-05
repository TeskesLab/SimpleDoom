#ifndef SIMPLEDOOM_WAD_TRACE_H
#define SIMPLEDOOM_WAD_TRACE_H

void d177_wad_trace_begin(void);
void d177_wad_trace_end(unsigned frame_ms, unsigned wad_ms);
void d177_wad_trace_lump(unsigned lump);
void d177_wad_trace_purge(void **owner, unsigned bytes);
void d177_wad_trace_composite(int building);

#endif
