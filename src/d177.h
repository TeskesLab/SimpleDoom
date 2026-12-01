#ifndef SIMPLEDOOM_D177_H
#define SIMPLEDOOM_D177_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define D177_LCD_WIDTH 160
#define D177_LCD_HEIGHT 128

void d177_init(void);
uint32_t d177_ticks_ms(void);
void d177_sleep_ms(uint32_t ms);
void d177_uart_write(const char *data, size_t length);
void d177_uart_puts(const char *text);
void d177_uart_hex(uint32_t value);

/* Read-only SPI NOR access at a byte offset, with 24-bit addresses. */
bool d177_flash_read(uint32_t offset, void *dest, size_t length);
uint32_t d177_flash_jedec(void);

void d177_keypad_init(void);
uint16_t d177_keypad_scan(void);

void d177_lcd_init(void);
/* Keep the shared SPI bus selected for the entire frame. Do not read NOR
 * until end_frame. Submit exactly D177_LCD_HEIGHT rows. */
void d177_lcd_begin_frame(void);
void d177_lcd_write_row(const uint8_t *pixels, unsigned stride, const uint16_t *palette);
void d177_lcd_end_frame(void);

#endif
