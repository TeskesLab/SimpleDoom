#ifndef SIMPLEDOOM_BUZZER_H
#define SIMPLEDOOM_BUZZER_H

#include <stdbool.h>
#include <stdint.h>

void d177_buzzer_init(void);
void d177_buzzer_tick(void);
void d177_buzzer_stop(void);
#ifdef SIMPLEDOOM_PCM
/* Publish one 140 Hz MUS tick; return the number of active voices. */
unsigned d177_music_tick(void);
/* Generate one 22,050 Hz signed sample within the music headroom. */
int d177_music_sample(void);
#else
/* Advance one 140 Hz MUS tick and return a DP pitch, or zero for silence. */
unsigned d177_music_tick(unsigned *level);
#endif

#endif
