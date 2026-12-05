/* Doom pitch divisors from Chocolate Doom's i_pcsound.c.
 * Copyright (C) 2005-2014 Simon Howard
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "buzzer.h"

#include "air105.h"
#include "air105_timer.h"
#include "deh_str.h"
#include "i_sound.h"
#include "m_misc.h"
#include "sysc.h"
#include "w_wad.h"

#ifdef SIMPLEDOOM_PCM
#include <stdlib.h>
#include "d177.h"
#include "pcmmix.h"
#endif

#define BUZZER_PIN GPIO_Pin_3
#ifndef SIMPLEDOOM_PCM
#define PC_PIT_HZ 1193181u
#endif
#define NOTE_RATE_HZ 140u
#define TICK_RATE_HZ 1000u
#define SFX_MAX_VOLUME 127u

#ifndef SIMPLEDOOM_PCM
static const uint16_t divisors[] = {
    0,
    6818, 6628, 6449, 6279, 6087, 5906, 5736, 5575,
    5423, 5279, 5120, 4971, 4830, 4697, 4554, 4435,
    4307, 4186, 4058, 3950, 3836, 3728, 3615, 3519,
    3418, 3323, 3224, 3131, 3043, 2960, 2875, 2794,
    2711, 2633, 2560, 2485, 2415, 2348, 2281, 2213,
    2153, 2089, 2032, 1975, 1918, 1864, 1810, 1757,
    1709, 1659, 1612, 1565, 1521, 1478, 1435, 1395,
    1355, 1316, 1280, 1242, 1207, 1173, 1140, 1107,
    1075, 1045, 1015, 986, 959, 931, 905, 879,
    854, 829, 806, 783, 760, 739, 718, 697,
    677, 658, 640, 621, 604, 586, 570, 553,
    538, 522, 507, 493, 479, 465, 452, 439,
    427, 415, 403, 391, 380, 369, 359, 348,
    339, 329, 319, 310, 302, 293, 285, 276,
    269, 261, 253, 246, 239, 232, 226, 219,
    213, 207, 201, 195, 190, 184, 179,
};
#endif

/* Only the foreground reads NOR; neither IRQ touches the shared SPI bus. */
#ifdef SIMPLEDOOM_PCM
#define PCM_CAPACITY (20u * 1024)
#define PCM_CARRIER_HZ 64000u
static uint8_t *effect;
static uint32_t carrier_period, carrier_amplitude;
static uint32_t loaded_step, effect_phase;
static unsigned idle_ticks, reported_music_voices;
static volatile unsigned peak_music_voices;
static bool mixer_active, effect_mixed, completion_reported;
static volatile unsigned mixed_effect_samples;
#else
static uint8_t effect[256];
#endif
static int loaded_lump = -1;
static int active_channel;
static uint16_t note_count, phase;
#ifndef SIMPLEDOOM_PCM
static uint16_t next_note;
#endif
static volatile bool playing;
static volatile uint8_t volume;
#ifndef SIMPLEDOOM_PCM
static uint8_t pwm_note, pwm_volume;
#endif
static volatile uint32_t pclk;

#ifndef SIMPLEDOOM_PCM
static void set_tone(unsigned note, unsigned level)
{
    if (note >= sizeof(divisors) / sizeof(divisors[0]) || level == 0)
        note = 0;
    if (note == pwm_note && (!note || level == pwm_volume))
        return;

    TIMM0->TIM[TIM_6].ControlReg = 0;
    if (note) {
        const uint32_t period = (uint32_t)(((uint64_t)pclk * divisors[note] + PC_PIT_HZ / 2)
                                           / PC_PIT_HZ);
        const uint32_t high = (period * level + SFX_MAX_VOLUME) / (2 * SFX_MAX_VOLUME);
        TIM_SetPWMPeriod(TIMM0, TIM_6, period - high - 1, high - 1);
        TIMM0->TIM[TIM_6].ControlReg = TIMER_CONTROL_REG_TIMER_ENABLE
                                   | TIMER_CONTROL_REG_TIMER_MODE
                                   | TIMER_CONTROL_REG_TIMER_INTERRUPT
                                   | TIMER_CONTROL_REG_TIMER_PWM;
        if (!pwm_note)
            GPIO_PinRemapConfig(GPIOG, BUZZER_PIN, GPIO_Remap_0);
    } else {
        GPIO_PinRemapConfig(GPIOG, BUZZER_PIN, GPIO_Remap_1);
    }
    pwm_note = note;
    pwm_volume = level;
}
#endif

#ifdef SIMPLEDOOM_PCM
static void pcm_enable(void)
{
    if (mixer_active)
        return;
    const uint32_t high = carrier_period / 2;
    TIM_SetPWMPeriod(TIMM0, TIM_6, carrier_period - high - 1, high - 1);
    TIMM0->TIM[TIM_6].ControlReg = TIMER_CONTROL_REG_TIMER_ENABLE
                               | TIMER_CONTROL_REG_TIMER_MODE
                               | TIMER_CONTROL_REG_TIMER_INTERRUPT
                               | TIMER_CONTROL_REG_TIMER_PWM;
    GPIO_PinRemapConfig(GPIOG, BUZZER_PIN, GPIO_Remap_0);
    idle_ticks = 0;
    mixer_active = true;
    TIMM0->TIM[TIM_5].ControlReg = TIMER_CONTROL_REG_TIMER_ENABLE | TIMER_CONTROL_REG_TIMER_MODE;
}

static void pcm_disable(void)
{
    TIMM0->TIM[TIM_5].ControlReg = 0;
    (void)TIMM0->TIM[TIM_5].EOI;
    NVIC_ClearPendingIRQ(TIM0_5_IRQn);
    TIMM0->TIM[TIM_6].ControlReg = 0;
    GPIO_PinRemapConfig(GPIOG, BUZZER_PIN, GPIO_Remap_1);
    mixer_active = false;
}

static void pcm_music(unsigned voices)
{
    if (voices > peak_music_voices)
        peak_music_voices = voices;
    if (voices || playing) {
        idle_ticks = 0;
        pcm_enable();
    } else if (mixer_active && ++idle_ticks == NOTE_RATE_HZ / 10) {
        /* Keep the carrier through short rests and between effects. */
        pcm_disable();
    }
}

void TIM_5_IRQHandler(void)
{
    (void)TIMM0->TIM[TIM_5].EOI;
    const int music = d177_music_sample();

    int sample = 0;
    if (playing) {
        sample = (int)effect[effect_phase >> 16] - 128;
        effect_mixed |= music != 0 && sample != 0 && volume != 0;
        effect_phase += loaded_step;
        if (effect_phase >> 16 >= note_count) {
            if (effect_mixed)
                mixed_effect_samples = note_count;
            playing = false;
        }
    }
    const uint32_t high = pcm_high_ticks(carrier_period, carrier_amplitude, sample, volume, music);
    TIMM0->TIM[TIM_6].LoadCount = carrier_period - high - 1;
    TIMM0->TIM_ReloadCount[TIM_6] = high - 1;
}

static void pcm_update(void)
{
    const unsigned voices = peak_music_voices;
    if (voices > 1 && voices > reported_music_voices) {
        reported_music_voices = voices;
        d177_uart_puts("PCM music voices=0x");
        d177_uart_hex(voices);
        d177_uart_puts("\r\n");
    }
    /* Report the first complete mixed effect in the foreground. */
    const unsigned count = mixed_effect_samples;
    if (count && !completion_reported) {
        completion_reported = true;
        d177_uart_puts("PCM mixed samples=0x");
        d177_uart_hex(count);
        d177_uart_puts("\r\n");
    }
}
#endif

void d177_buzzer_tick(void)
{
    if (!pclk)
        return;
    phase += NOTE_RATE_HZ;
    if (phase < TICK_RATE_HZ)
        return;
    phase -= TICK_RATE_HZ;
#ifdef SIMPLEDOOM_PCM
    pcm_music(d177_music_tick());
#else
    unsigned level = 0;
    unsigned note = d177_music_tick(&level);
    if (playing) {
        if (next_note == note_count) {
            playing = false;
        } else {
            note = effect[4 + next_note++];
            level = volume;
        }
    }
    set_tone(note, level);
#endif
}

void d177_buzzer_stop(void)
{
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
#ifdef SIMPLEDOOM_PCM
    pcm_disable();
#else
    set_tone(0, 0);
#endif
    playing = false;
    __set_PRIMASK(mask);
}

void d177_buzzer_init(void)
{
    if (pclk)
        return;
    SYSCTRL_ClocksTypeDef clocks;
    SYSCTRL_GetClocksFreq(&clocks);
    phase = TICK_RATE_HZ - NOTE_RATE_HZ;
    GPIO_InitTypeDef gpio;
    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin = BUZZER_PIN;
    gpio.GPIO_Mode = GPIO_Mode_Out_PP;
    gpio.GPIO_Remap = GPIO_Remap_1;
    GPIO_Init(GPIOG, &gpio);
    GPIO_ResetBits(GPIOG, BUZZER_PIN);
    SYSCTRL_APBPeriphClockCmd(SYSCTRL_APBPeriph_TIMM0, ENABLE);
    TIMM0->TIM[TIM_6].ControlReg = 0;
    __DMB();
#ifdef SIMPLEDOOM_PCM
    carrier_period = (clocks.PCLK_Frequency + PCM_CARRIER_HZ / 2) / PCM_CARRIER_HZ;
    carrier_amplitude = carrier_period / 4;
    TIMM0->TIM[TIM_5].LoadCount = (clocks.PCLK_Frequency + PCM_SAMPLE_HZ / 2) / PCM_SAMPLE_HZ - 1;
    NVIC_SetPriority(TIM0_5_IRQn, 2);
    NVIC_EnableIRQ(TIM0_5_IRQn);
#endif
    pclk = clocks.PCLK_Frequency;
}

static boolean init(boolean use_sfx_prefix)
{
    (void)use_sfx_prefix;
#ifdef SIMPLEDOOM_PCM
    if (!effect)
        effect = malloc(PCM_CAPACITY);
    if (!effect) {
        d177_uart_puts("PCM buffer allocation failed\r\n");
        return false;
    }
#endif
    d177_buzzer_init();
    return true;
}

static int lookup(sfxinfo_t *sfx)
{
    if (sfx->link)
        sfx = sfx->link;
    char name[9];
#ifdef SIMPLEDOOM_PCM
    M_snprintf(name, sizeof(name), "ds%s", DEH_String(sfx->name));
#else
    M_snprintf(name, sizeof(name), "dp%s", DEH_String(sfx->name));
#endif
    return W_CheckNumForName(name);
}

static int start(sfxinfo_t *sfx, int channel, int vol, int sep)
{
    (void)sep;
    const int lump = sfx->lumpnum;
    if (lump < 0 || !vol)
        return -1;
#ifdef SIMPLEDOOM_PCM
    if (lump != loaded_lump) {
        const lumpinfo_t *entry = &lumpinfo[lump];
        uint8_t header[8];
        if (entry->size < (int)sizeof(header) ||
            W_Read(entry->wad_file, entry->position, header, sizeof(header)) != sizeof(header) ||
            header[0] != 3 || header[1] != 0)
            return -1;
        const uint32_t rate = header[2] | ((uint32_t)header[3] << 8);
        const uint32_t length = header[4] | ((uint32_t)header[5] << 8)
                              | ((uint32_t)header[6] << 16) | ((uint32_t)header[7] << 24);
        if (rate < 4000 || rate > PCM_SAMPLE_HZ || length <= 48 ||
            length > (uint32_t)entry->size - sizeof(header) || length - 32 > PCM_CAPACITY)
            return -1;
        playing = false; /* IRQ stops reading the buffer; music keeps playing. */
        __DMB();
        loaded_lump = -1;
        const uint32_t count = length - 32;
        if (W_Read(entry->wad_file, entry->position + sizeof(header) + 16, effect, count) != count)
            return -1;
        note_count = count;
        loaded_step = pcm_step(rate);
        loaded_lump = lump;
    }
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    playing = false;
    active_channel = channel;
    effect_phase = 0;
    effect_mixed = false;
    volume = vol;
    __DMB();
    playing = true;
    pcm_enable();
    __set_PRIMASK(mask);
#else
    const int length = W_LumpLength(lump);
    if (length < 4 || length > (int)sizeof(effect))
        return -1;

    d177_buzzer_stop();
    if (lump != loaded_lump) {
        W_ReadLump(lump, effect);
        loaded_lump = lump;
    }
    const unsigned count = effect[2] | ((unsigned)effect[3] << 8);
    if (effect[0] || effect[1] || !count || count > (unsigned)(length - 4))
        return -1;

    active_channel = channel;
    note_count = count;
    next_note = 0;
    volume = vol;
    __DMB();
    playing = true;
#endif
    return channel;
}

static boolean is_playing(int channel)
{
    return playing && channel == active_channel;
}

static void stop(int channel)
{
    if (is_playing(channel)) {
#ifdef SIMPLEDOOM_PCM
        playing = false;
#else
        d177_buzzer_stop();
#endif
    }
}

static void update_params(int channel, int vol, int sep)
{
    (void)sep;
    if (is_playing(channel))
        volume = vol;
}

static snddevice_t devices[] = {SNDDEVICE_PCSPEAKER};
sound_module_t d177_buzzer_module = {
    .sound_devices = devices,
    .num_sound_devices = sizeof(devices) / sizeof(devices[0]),
    .Init = init,
    .Shutdown = d177_buzzer_stop,
    .GetSfxLumpNum = lookup,
#ifdef SIMPLEDOOM_PCM
    .Update = pcm_update,
#endif
    .UpdateSoundParams = update_params,
    .StartSound = start,
    .StopSound = stop,
    .SoundIsPlaying = is_playing,
};
