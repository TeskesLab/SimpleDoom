#include "d177.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>

#include "doomgeneric.h"
#include "doomkeys.h"
#include "i_video.h"
#include "m_argv.h"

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
    static char *args[] = {"simpledoom", "-iwad", "doom1.wad", "-nosound", NULL};
    d177_init();
    setvbuf(stdout, NULL, _IONBF, 0);
    d177_lcd_init();
    d177_keypad_init();
    d177_iwad_init();
    myargc = sizeof(args) / sizeof(*args) - 1;
    myargv = args;
    D_DoomMain();
    for (;;) {
        doomgeneric_Tick();
    }
}
