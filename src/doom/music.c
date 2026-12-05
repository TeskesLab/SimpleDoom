#include "buzzer.h"

#include <string.h>

#include "air105.h"
#include "i_sound.h"

enum { MUS_CHANNELS = 15 }; /* Channel 15 is percussion. */

#ifdef SIMPLEDOOM_PCM
#include "pcmmix.h"

_Static_assert(PCM_SAMPLE_HZ == 22050, "Update the MUS phase steps for the new sample rate");

/* The shareware IWAD uses at most 11 simultaneous melodic notes. */
enum { MUS_VOICES = 12, MUS_GAIN = 127 };

static struct {
    uint8_t key, channel, velocity; /* key zero is free; otherwise MIDI key + 1. */
} voices[MUS_VOICES];
static uint8_t velocity[MUS_CHANNELS], channel_gain[MUS_CHANNELS], bend[MUS_CHANNELS];
static unsigned next_voice, published_volume;
static bool mix_dirty;

/* SysTick fills the inactive bank. The sample IRQ has higher priority and
 * sees only the published bank; it alone advances oscillator phases. */
static struct music_mix {
    struct {
        uint16_t step;
        uint8_t slot, gain;
    } tones[MUS_VOICES];
    unsigned count;
} mixes[2];
static volatile unsigned published_mix;
static uint16_t phases[MUS_VOICES];

static unsigned midi_step(unsigned key)
{
    /* Q16 phase steps at 22,050 Hz, MIDI keys 108 (C8) through 119. */
    static const uint16_t octave[] = {
        12442, 13182, 13966, 14796, 15676, 16609,
        17596, 18643, 19751, 20926, 22170, 23489,
    };
    const unsigned shift = 9 - key / 12;
    return (octave[key % 12] + ((1u << shift) >> 1)) >> shift;
}

static uint16_t note_step(unsigned key, unsigned wheel)
{
    /* Use the pitch range that was audible with direct buzzer tones. */
    while (key < 53)
        key += 12;
    while (key > 100)
        key -= 12;
    /* MUS wheel 128 is centered; 64 units bend by one semitone. */
    key = key + wheel / 64 - 2;
    const unsigned lo = midi_step(key);
    return lo + ((midi_step(key + 1) - lo) * (wheel % 64) + 32) / 64;
}

static void note_event(unsigned channel, unsigned op, unsigned value, unsigned param)
{
    if (channel >= MUS_CHANNELS)
        return;
    const unsigned key = (value & 127) + 1;
    if (op == 1 && (value & 128))
        velocity[channel] = param & 127;
    if (op == 1 && !velocity[channel])
        op = 0;
    if (op == 1) {
        unsigned slot = MUS_VOICES;
        for (unsigned i = 0; i < MUS_VOICES; ++i) {
            if (voices[i].key == key && voices[i].channel == channel) {
                slot = i;
                break;
            }
            if (!voices[i].key && slot == MUS_VOICES)
                slot = i;
        }
        if (slot == MUS_VOICES) {
            slot = next_voice;
            next_voice = (next_voice + 1) % MUS_VOICES;
        }
        voices[slot].key = key;
        voices[slot].channel = channel;
        voices[slot].velocity = velocity[channel];
    } else if (op == 0 || (op == 3 && (value == 10 || value == 11))) {
        for (unsigned i = 0; i < MUS_VOICES; ++i) {
            if (voices[i].channel == channel && (op == 3 || voices[i].key == key))
                voices[i].key = 0;
        }
    } else if (op == 2) {
        bend[channel] = value;
    } else if (op == 4 && value == 3) {
        channel_gain[channel] = param & 127;
    } else {
        return;
    }
    mix_dirty = true;
}
#endif

/* The engine keeps the registered WAD lump pinned until UnRegisterSong.
 * Only SysTick reads the score; the foreground masks IRQs to change its state. */
static struct {
    const uint8_t *score, *end, *next;
    uint32_t wait;
#ifndef SIMPLEDOOM_PCM
    uint8_t notes[MUS_CHANNELS]; /* MIDI key + 1. */
#endif
    bool loop, paused;
} music;
static volatile uint8_t music_volume;

static unsigned le16(const uint8_t *p)
{
    return p[0] | ((unsigned)p[1] << 8);
}

static void *register_song(void *data, int length)
{
    const uint8_t *header = data;
    if (length < 16 || memcmp(header, "MUS\x1a", 4) != 0)
        return NULL;
    const unsigned size = le16(header + 4);
    const unsigned offset = le16(header + 6);
    if (offset < 16 || offset > (unsigned)length || !size || size > (unsigned)length - offset)
        return NULL;
    music.score = header + offset;
    music.end = music.score + size;
    return data;
}

static void stop_song(void)
{
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    music.next = NULL;
    __set_PRIMASK(mask);
}

static void unregister_song(void *handle)
{
    if (!handle)
        return;
    stop_song();
    music.score = NULL;
    music.end = NULL;
}

static void restart_song(void)
{
#ifdef SIMPLEDOOM_PCM
    memset(voices, 0, sizeof(voices));
    memset(velocity, MUS_GAIN, sizeof(velocity));
    memset(channel_gain, MUS_GAIN, sizeof(channel_gain));
    memset(bend, 128, sizeof(bend));
    next_voice = 0;
    mix_dirty = true;
#else
    memset(music.notes, 0, sizeof(music.notes));
#endif
    music.wait = 0;
    music.next = music.score;
}

static void play_song(void *handle, boolean loop)
{
    if (!handle)
        return;
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    music.loop = loop;
    music.paused = false;
    restart_song();
    __set_PRIMASK(mask);
}

static void set_paused(bool paused)
{
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    music.paused = paused;
    __set_PRIMASK(mask);
}

static void pause_song(void) { set_paused(true); }
static void resume_song(void) { set_paused(false); }
static void set_music_volume(int volume) { music_volume = volume; }

static boolean is_playing(void)
{
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    const bool active = music.next != NULL;
    __set_PRIMASK(mask);
    return active;
}

static bool read_delay(const uint8_t **pos)
{
    uint32_t delay = 0;
    for (unsigned i = 0; i < 4 && *pos != music.end; ++i) {
        const unsigned byte = *(*pos)++;
        delay = (delay << 7) | (byte & 0x7f);
        if (!(byte & 0x80)) {
            music.wait = delay;
            return true;
        }
    }
    return false;
}

/* Consume at most 64 records per IRQ. If more share a timestamp, resume the
 * group on the next tick rather than starving SPI or keypad processing. */
static void advance(void)
{
    if (music.wait && --music.wait)
        return;
    const uint8_t *pos = music.next;
    for (unsigned i = 0; i < 64; ++i) {
        if (pos == music.end)
            break;
        const unsigned event = *pos++;
        const unsigned op = (event >> 4) & 7;
        const unsigned channel = event & 15;
        if (op == 6) {
            if (music.loop)
                restart_song();
            else
                music.next = NULL;
            return;
        }
        if (op > 4 || pos == music.end)
            break;
        const unsigned value = *pos++;
        unsigned param = 0;
        if (op == 4 || (op == 1 && (value & 0x80))) {
            if (pos == music.end)
                break;
            param = *pos++;
        }
#ifdef SIMPLEDOOM_PCM
        note_event(channel, op, value, param);
#else
        (void)param;
        if (channel < MUS_CHANNELS) {
            const unsigned key = (value & 0x7f) + 1;
            if (op == 1)
                music.notes[channel] = key;
            else if ((op == 0 && music.notes[channel] == key) ||
                     (op == 3 && (value == 10 || value == 11)))
                music.notes[channel] = 0;
        }
#endif
        if (event & 0x80) {
            if (!read_delay(&pos))
                break;
            if (music.wait) {
                music.next = pos;
                return;
            }
        }
        music.next = pos;
        if (i == 63)
            return;
    }
    music.next = NULL; /* Invalid or truncated score. */
}

#ifdef SIMPLEDOOM_PCM
unsigned d177_music_tick(void)
{
    if (music.next && !music.paused)
        advance();
    const unsigned level = music.next && !music.paused ? music_volume : 0;
    if (!mix_dirty && level == published_volume)
        return mixes[published_mix].count;

    const unsigned bank = published_mix ^ 1u;
    struct music_mix *mix = &mixes[bank];
    unsigned count = 0;
    unsigned lead = 0, lead_key = 0, total = 0;
    if (level) {
        for (unsigned i = 0; i < MUS_VOICES; ++i) {
            const unsigned ch = voices[i].channel;
            if (voices[i].key && channel_gain[ch]) {
                const unsigned gain = (voices[i].velocity * channel_gain[ch] + MUS_GAIN / 2)
                                    / MUS_GAIN;
                if (gain) {
                    if (voices[i].key > lead_key) {
                        lead = count;
                        lead_key = voices[i].key;
                    }
                    total += gain;
                    mix->tones[count].step = note_step(voices[i].key - 1, bend[ch]);
                    mix->tones[count].slot = i;
                    mix->tones[count++].gain = gain;
                }
            }
        }
        if (count) {
            /* Keep the melody distinct: all other voices together get up
             * to half its gain. */
            total -= mix->tones[lead].gain;
            const unsigned scale = 2 * (total > MUS_GAIN ? total : MUS_GAIN);
            for (unsigned i = 0; i < count; ++i)
                mix->tones[i].gain = i == lead ? level : level * mix->tones[i].gain / scale;
        }
    }
    mix->count = count;
    __DMB();
    published_mix = bank;
    published_volume = level;
    mix_dirty = false;
    return count;
}

int d177_music_sample(void)
{
    const struct music_mix *mix = &mixes[published_mix];
    int sum = 0;
    for (unsigned i = 0; i < mix->count; ++i) {
        const unsigned slot = mix->tones[i].slot;
        phases[slot] += mix->tones[i].step;
        const int gain = mix->tones[i].gain;
        sum += phases[slot] & 0x8000 ? gain : -gain;
    }
    const int sample = sum / 2;
    return sample > 63 ? 63 : sample < -63 ? -63 : sample;
}
#else
unsigned d177_music_tick(unsigned *level)
{
    if (!music.next || music.paused)
        return 0;
    advance();
    if (!music.next || !music_volume)
        return 0;
    unsigned key = 0;
    for (unsigned ch = 0; ch < sizeof(music.notes); ++ch) {
        if (music.notes[ch] > key)
            key = music.notes[ch];
    }
    if (!key)
        return 0;
    /* Keep the buzzer in a useful range, preserving the note's pitch class. */
    --key;
    while (key < 53)
        key += 12;
    while (key > 100)
        key -= 12;
    *level = music_volume;
    return 1 + 2 * (key - 53); /* DP note 1 = F3; two steps per semitone. */
}
#endif

static boolean init(void)
{
    d177_buzzer_init();
    return true;
}

music_module_t d177_music_module = {
    .Init = init,
    .Shutdown = stop_song,
    .SetMusicVolume = set_music_volume,
    .PauseMusic = pause_song,
    .ResumeMusic = resume_song,
    .RegisterSong = register_song,
    .UnRegisterSong = unregister_song,
    .PlaySong = play_song,
    .StopSong = stop_song,
    .MusicIsPlaying = is_playing,
};
