#include "d177.h"
#include "buzzer.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>

#include "doomgeneric.h"
#include "doomkeys.h"
#include "i_sound.h"
#include "i_video.h"
#include "m_argv.h"

#ifdef SIMPLEDOOM_PROFILE
#include "air105.h"
#include "profile.h"
#include "sysc.h"
#include "d_loop.h"
#include "doomstat.h"
#ifdef SIMPLEDOOM_WAD_TRACE
#include "wadtrace.h"
#endif
#ifdef SIMPLEDOOM_RENDER_PROFILE
#include "renderprofile.h"
#endif

static struct frame_profile {
    uint32_t start, frames, sim_ms, lcd_ms, max_ms, wad_reads, wad_bytes;
    uint32_t wad_ticks, sim_wad_ticks;
    int start_tic;
} profile;
static uint32_t profile_ticks_per_ms;

void d177_profile_wad_read(size_t bytes, uint32_t ticks)
{
    ++profile.wad_reads;
    profile.wad_bytes += bytes;
    profile.wad_ticks += ticks;
#ifdef SIMPLEDOOM_RENDER_PROFILE
    d177_render_profile_nor(ticks);
#endif
}

void __real_TryRunTics(void);

void __wrap_TryRunTics(void)
{
    const uint32_t start = d177_ticks_ms();
    const uint32_t wad_start = profile.wad_ticks;
    __real_TryRunTics();
    profile.sim_ms += d177_ticks_ms() - start;
    profile.sim_wad_ticks += profile.wad_ticks - wad_start;
}

static void profile_init(void)
{
    SYSCTRL_ClocksTypeDef clocks;
    SYSCTRL_GetClocksFreq(&clocks);
    /* Channel 6 drives the buzzer. Reserve channel 0 for a free-running
     * PCLK countdown, with interrupts masked and no GPIO output. */
    SYSCTRL_APBPeriphClockCmd(SYSCTRL_APBPeriph_TIMM0, ENABLE);
    TIMM0->TIM[0].ControlReg = 0;
    TIMM0->TIM[0].LoadCount = UINT32_MAX;
    TIMM0->TIM[0].ControlReg = TIMER_CONTROL_REG_TIMER_MODE
                           | TIMER_CONTROL_REG_TIMER_ENABLE
                           | TIMER_CONTROL_REG_TIMER_INTERRUPT;
    profile_ticks_per_ms = clocks.PCLK_Frequency / 1000;
}

static void profile_reset(void)
{
    profile = (struct frame_profile){.start = d177_ticks_ms(), .start_tic = gametic};
}

static void profile_frame(uint32_t frame_ms)
{
    if (frame_ms > profile.max_ms)
        profile.max_ms = frame_ms;
    const uint32_t now = d177_ticks_ms();
    const uint32_t window = now - profile.start;
    if (window < 1000)
        return;
    const uint32_t timed = profile.sim_ms + profile.lcd_ms;
    const unsigned long wad_ms = profile.wad_ticks / profile_ticks_per_ms;
    const unsigned long wad_sim_ms = profile.sim_wad_ticks / profile_ticks_per_ms;
    printf("perf ms=%lu window=%lu state=%d demo=%d map=%d:%d frames=%lu tics=%d "
           "sim_ms=%lu lcd_ms=%lu other_ms=%lu max_ms=%lu wad_reads=%lu wad_bytes=%lu "
           "wad_ms=%lu wad_sim_ms=%lu\r\n",
           (unsigned long)now, (unsigned long)window, gamestate, demoplayback,
           gameepisode, gamemap, (unsigned long)profile.frames, gametic - profile.start_tic,
           (unsigned long)profile.sim_ms, (unsigned long)profile.lcd_ms,
           (unsigned long)(window > timed ? window - timed : 0),
           (unsigned long)profile.max_ms, (unsigned long)profile.wad_reads,
           (unsigned long)profile.wad_bytes, wad_ms, wad_sim_ms);
    profile_reset();
}
#endif

#define ZONE_BYTES (576 * 1024)
#define LCD_GAME_ROWS (D177_LCD_WIDTH * 3 / 4)
#define LCD_BORDER_ROWS ((D177_LCD_HEIGHT - LCD_GAME_ROWS) / 2)

static uint64_t zone[ZONE_BYTES / sizeof(uint64_t)];

void D_DoomMain(void);
void d177_iwad_init(void);

byte *__wrap_I_ZoneBase(int *length)
{
    *length = sizeof(zone);
    return (byte *)zone;
}

/* The SDK linker reserves RAM below .data; do not let newlib's heap
 * grow through the engine's globals when that reservation fills. */
void *_sbrk(ptrdiff_t increment)
{
    extern char end[], _sdata[];
    static uintptr_t current;
    const uintptr_t base = (uintptr_t)end;
    const uintptr_t limit = (uintptr_t)_sdata;
    if (!current) {
        current = base;
    }
    if (increment < -(ptrdiff_t)(current - base) ||
        increment > (ptrdiff_t)(limit - current)) {
        errno = ENOMEM;
        return (void *)-1;
    }
    const uintptr_t previous = current;
    current += increment;
    return (void *)previous;
}

int _write(int fd, const char *data, size_t length)
{
    if (fd != 1 && fd != 2) {
        /* Only UART0 is writable. */
        errno = EBADF;
        return -1;
    }
    d177_uart_write(data, length);
    return length;
}

int mkdir(const char *path, unsigned mode)
{
    (void)path;
    (void)mode;
    errno = EROFS;
    return -1;
}

void __wrap_I_Error(char *format, ...)
{
    I_StopSong();
    d177_buzzer_stop();
    va_list args;
    va_start(args, format);
    fputs("Doom error: ", stderr);
    vfprintf(stderr, format, args);
    fputs("\r\n", stderr);
    va_end(args);
    fflush(stderr);
    for (;;) {
        d177_sleep_ms(1000);
    }
}

uint32_t DG_GetTicksMs(void)
{
    return d177_ticks_ms();
}

void DG_SleepMs(uint32_t ms)
{
    d177_sleep_ms(ms);
}

void DG_SetWindowTitle(const char *title)
{
    d177_uart_puts(title);
    d177_uart_puts("\r\n");
}

void __wrap_I_FinishUpdate(void)
{
#ifdef SIMPLEDOOM_PROFILE
    const uint32_t start = d177_ticks_ms();
#endif
    static uint16_t palette[256];
    static const uint8_t border[D177_LCD_WIDTH];
    static const uint16_t black[] = {0};
    if (palette_changed) {
        for (unsigned i = 0; i < 256; ++i) {
            palette[i] = ((colors[i].r & 0xf8u) << 8) |
                         ((colors[i].g & 0xfcu) << 3) | (colors[i].b >> 3);
        }
        palette_changed = false;
    }

    /* Fit the 4:3 intended aspect ratio, not the 320:200 pixel ratio. */
    d177_lcd_begin_frame();
    for (unsigned row = 0; row < D177_LCD_HEIGHT; ++row) {
        if (row < LCD_BORDER_ROWS || row >= LCD_BORDER_ROWS + LCD_GAME_ROWS) {
            d177_lcd_write_row(border, 1, black);
        } else {
            const unsigned y = (row - LCD_BORDER_ROWS) * SCREENHEIGHT / LCD_GAME_ROWS;
            d177_lcd_write_row(I_VideoBuffer + y * SCREENWIDTH, SCREENWIDTH / D177_LCD_WIDTH, palette);
        }
    }
    d177_lcd_end_frame();
#ifdef SIMPLEDOOM_PROFILE
    ++profile.frames;
    profile.lcd_ms += d177_ticks_ms() - start;
#endif
}

int DG_GetKey(int *pressed, unsigned char *key)
{
    static const unsigned char map[16] = {
        '1', KEY_UPARROW, '2', 0,
        KEY_LEFTARROW, KEY_FIRE, KEY_RIGHTARROW, 0,
        '3', KEY_DOWNARROW, '4', 0,
        KEY_ESCAPE, KEY_USE, KEY_ENTER, KEY_TAB,
    };
    static uint16_t previous, pending;
    if (!pending) {
        const uint16_t keys = d177_keypad_scan();
#ifdef SIMPLEDOOM_KEY_TRACE
        if (keys != previous) {
            d177_uart_puts("KEY matrix=0x");
            d177_uart_hex(keys);
            d177_uart_puts("\r\n");
        }
#endif
        pending = previous ^ keys;
        previous = keys;
    }
    while (pending) {
        const unsigned index = __builtin_ctz((unsigned)pending);
        const uint16_t bit = 1u << index;
        pending ^= bit;
        if (map[index]) {
            *pressed = (previous & bit) != 0;
            *key = map[index];
            return 1;
        }
    }
    return 0;
}

int main(void)
{
    static char *args[] = {"simpledoom", "-iwad", "doom1.wad", NULL};
    d177_init();
    setvbuf(stdout, NULL, _IONBF, 0);
    d177_lcd_init();
#ifdef SIMPLEDOOM_KEY_TRACE
    void d177_probe_keypad(void);
    d177_probe_keypad();
#endif
    d177_keypad_init();
    d177_iwad_init();
    myargc = sizeof(args) / sizeof(*args) - 1;
    myargv = args;
    D_DoomMain();
#ifdef SIMPLEDOOM_PROFILE
    profile_init();
    profile_reset();
#endif
    for (;;) {
#ifdef SIMPLEDOOM_WAD_TRACE
        const uint32_t wad_start = profile.wad_ticks;
        d177_wad_trace_begin();
#endif
#ifdef SIMPLEDOOM_PROFILE
        const uint32_t start = d177_ticks_ms();
#endif
#ifdef SIMPLEDOOM_RENDER_PROFILE
        d177_render_profile_begin();
#endif
        doomgeneric_Tick();
#ifdef SIMPLEDOOM_WAD_TRACE
        const uint32_t frame_ms = d177_ticks_ms() - start;
        const uint32_t wad_ms = (profile.wad_ticks - wad_start) / profile_ticks_per_ms;
        profile_frame(frame_ms);
        d177_wad_trace_end(frame_ms, wad_ms);
#elif defined(SIMPLEDOOM_PROFILE)
        const uint32_t frame_ms = d177_ticks_ms() - start;
        profile_frame(frame_ms);
#ifdef SIMPLEDOOM_RENDER_PROFILE
        d177_render_profile_end(frame_ms, profile_ticks_per_ms);
#endif
#endif
    }
}
