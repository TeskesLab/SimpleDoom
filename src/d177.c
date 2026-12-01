#include "d177.h"

#include "air105.h"
#include "air105_spi.h"
#include "sysc.h"
#include "uart.h"

#define FLASH_CS GPIO_Pin_5
#define LCD_RST GPIO_Pin_13
#define LCD_CS GPIO_Pin_14
#define LCD_DC GPIO_Pin_15
#define LCD_POWER GPIO_Pin_4
#define LCD_BACKLIGHT GPIO_Pin_8
#define FLASH_ADDRESS_SPACE (1u << 24)
#define NOR_CLOCK_DIV SPI_BaudRatePrescaler_4
#define LCD_CLOCK_DIV SPI_BaudRatePrescaler_16

static volatile uint32_t tick_ms;
static uint32_t cycles_per_ms;

void SysTick_Handler(void)
{
    ++tick_ms;
}

uint32_t d177_ticks_ms(void)
{
    return tick_ms;
}

void d177_sleep_ms(uint32_t ms)
{
    const uint32_t start = tick_ms;
    while (tick_ms - start < ms) {
        __WFI();
    }
}

static void keypad_settle(void)
{
    const uint32_t start = SysTick->VAL;
    const uint32_t cycles = cycles_per_ms / 100; /* 10 microseconds */
    uint32_t now;
    do {
        now = SysTick->VAL;
    } while ((now <= start ? start - now : start + cycles_per_ms - now) < cycles);
}

static void gpio_config(GPIO_TypeDef *port, uint32_t pins, uint32_t mode, uint32_t remap)
{
    GPIO_InitTypeDef cfg;
    GPIO_StructInit(&cfg);
    cfg.GPIO_Pin = pins;
    cfg.GPIO_Mode = mode;
    cfg.GPIO_Remap = remap;
    GPIO_Init(port, &cfg);
}

void d177_init(void)
{
    SYSCTRL->CG_CTRL1 = SYSCTRL_APBPeriph_ALL;
    SYSCTRL->SOFT_RST1 = SYSCTRL_APBPeriph_ALL;
    SYSCTRL_PLLConfig(SYSCTRL_PLL_168MHz);
    SYSCTRL_PLLDivConfig(1);
    SYSCTRL_HCLKConfig(0);
    SYSCTRL_PCLKConfig(1);
    SYSCTRL_ClocksTypeDef clocks;
    SYSCTRL_GetClocksFreq(&clocks);
    /* CMSIS SysTick_Config selects the core clock, not HCLK. */
    cycles_per_ms = clocks.CPU_Frequency / 1000;
    SysTick_Config(cycles_per_ms);

    GPIO_PinRemapConfig(GPIOA, GPIO_Pin_0 | GPIO_Pin_1, GPIO_Remap_0);
    SYSCTRL_APBPeriphResetCmd(SYSCTRL_APBPeriph_UART0, DISABLE);
    UART_InitTypeDef uart;
    uart.UART_BaudRate = 115200;
    uart.UART_WordLength = UART_WordLength_8b;
    uart.UART_StopBits = UART_StopBits_1;
    uart.UART_Parity = UART_Parity_No;
    UART_Init(UART0, &uart);

    GPIO_SetBits(GPIOA, FLASH_CS);
    GPIO_SetBits(GPIOG, LCD_CS);
    gpio_config(GPIOA, FLASH_CS, GPIO_Mode_Out_PP, GPIO_Remap_1);
    gpio_config(GPIOG, LCD_RST | LCD_CS | LCD_DC | LCD_POWER, GPIO_Mode_Out_PP, GPIO_Remap_1);
    gpio_config(GPIOH, LCD_BACKLIGHT, GPIO_Mode_Out_PP, GPIO_Remap_0);
    gpio_config(GPIOD, GPIO_Pin_8 | GPIO_Pin_10, GPIO_Mode_Out_PP, GPIO_Remap_0);
    gpio_config(GPIOD, GPIO_Pin_11, GPIO_Mode_IPU, GPIO_Remap_0);
    SYSCTRL_APBPeriphClockCmd(SYSCTRL_APBPeriph_SPI3, ENABLE);
    SYSCTRL_APBPeriphResetCmd(SYSCTRL_APBPeriph_SPI3, ENABLE);

    SPI_InitTypeDef spi;
    SPI_StructInit(&spi);
    spi.SPI_Mode = SPI_Mode_Master;
    /* Select the controller's internal slave slot; PA5 and PG14 drive
     * the actual chip selects. */
    spi.SPI_BaudRatePrescaler = NOR_CLOCK_DIV;
    SPI_Init(SPIM3, &spi);
    SPI_Cmd(SPIM3, ENABLE);
    d177_sleep_ms(10);
}

static void uart_putc(char c)
{
    while (!(UART0->LSR & UART_LSR_THRE)) {}
    UART0->OFFSET_0.THR = (uint8_t)c;
}

void d177_uart_write(const char *data, size_t length)
{
    while (length--) {
        uart_putc(*data++);
    }
}

void d177_uart_puts(const char *text)
{
    while (*text) {
        uart_putc(*text++);
    }
}

void d177_keypad_init(void)
{
    const uint16_t rows = GPIO_Pin_0 | GPIO_Pin_1 | GPIO_Pin_2 | GPIO_Pin_3;
    const uint16_t cols = GPIO_Pin_8 | GPIO_Pin_9 | GPIO_Pin_10 | GPIO_Pin_12;
    gpio_config(GPIOH, rows, GPIO_Mode_IN_FLOATING, GPIO_Remap_1);
    GPIO_ResetBits(GPIOH, rows);
    gpio_config(GPIOF, cols, GPIO_Mode_IPU, GPIO_Remap_1);
}

uint16_t d177_keypad_scan(void)
{
    uint16_t keys = 0;
    for (unsigned row = 0; row < 4; ++row) {
        const uint16_t pin = 1u << row;
        /* Drive one row low; the other rows are high impedance. */
        GPIOH->OEN &= ~pin;
        keypad_settle();
        const uint16_t low = ~GPIO_ReadInputData(GPIOF);
        const unsigned cols = ((low >> 8) & 7u) | ((low >> 9) & 8u);
        keys |= cols << (row * 4);
        GPIOH->OEN |= pin;
    }
    return keys;
}

void d177_uart_hex(uint32_t value)
{
    static const char digits[] = "0123456789abcdef";
    for (int shift = 28; shift >= 0; shift -= 4) {
        uart_putc(digits[(value >> shift) & 0xf]);
    }
}

static inline uint8_t spi_exchange(uint8_t byte)
{
    SPIM3->DR = byte;
    while (!(SPIM3->SR & SPI_SR_RFNE)) {}
    return (uint8_t)SPIM3->DR;
}

static void spi_clock(uint32_t divider)
{
    if (SPIM3->BAUDR != divider) {
        while (SPIM3->SR & SPI_SR_BUSY) {}
        SPIM3->SSIENR = 0;
        SPIM3->BAUDR = divider;
        SPIM3->SSIENR = 1;
    }
}

uint32_t d177_flash_jedec(void)
{
    uint32_t id = 0;
    spi_clock(NOR_CLOCK_DIV);
    GPIO_ResetBits(GPIOA, FLASH_CS);
    spi_exchange(0x9f);
    for (unsigned i = 0; i < 3; ++i) {
        id = (id << 8) | spi_exchange(0);
    }
    GPIO_SetBits(GPIOA, FLASH_CS);
    return id;
}

bool d177_flash_read(uint32_t offset, void *dest, size_t length)
{
    if (offset > FLASH_ADDRESS_SPACE || length > FLASH_ADDRESS_SPACE - offset) {
        return false;
    }
    if (!length) {
        return true;
    }
    uint8_t *out = dest;
    spi_clock(NOR_CLOCK_DIV);
    GPIO_ResetBits(GPIOA, FLASH_CS);
    spi_exchange(0x03);
    spi_exchange(offset >> 16);
    spi_exchange(offset >> 8);
    spi_exchange(offset);
    while (length--) {
        *out++ = spi_exchange(0);
    }
    GPIO_SetBits(GPIOA, FLASH_CS);
    return true;
}

static void lcd_cmd(uint8_t cmd, const uint8_t *params, unsigned count)
{
    GPIO_ResetBits(GPIOG, LCD_DC);
    GPIO_ResetBits(GPIOG, LCD_CS);
    spi_exchange(cmd);
    GPIO_SetBits(GPIOG, LCD_CS);
    if (count) {
        GPIO_SetBits(GPIOG, LCD_DC);
        GPIO_ResetBits(GPIOG, LCD_CS);
        while (count--) {
            spi_exchange(*params++);
        }
        GPIO_SetBits(GPIOG, LCD_CS);
    }
}

void d177_lcd_init(void)
{
    /* Panel timing, gamma, orientation and color mode from Crasharalho. */
    static const struct {
        uint8_t cmd, count, params[16];
    } setup[] = {
        {0xb1, 3, {0x05, 0x3c, 0x3c}},
        {0xb2, 3, {0x05, 0x3c, 0x3c}},
        {0xb3, 6, {0x05, 0x3c, 0x3c, 0x05, 0x3c, 0x3c}},
        {0xb4, 1, {0x03}},
        {0xc0, 3, {0x28, 0x08, 0x04}},
        {0xc1, 1, {0xc0}},
        {0xc2, 2, {0x0d, 0x00}},
        {0xc3, 2, {0x8d, 0x2a}},
        {0xc4, 2, {0x8d, 0xee}},
        {0xc5, 1, {0x1a}},
        {0x36, 1, {0x60}},
        {0xe0, 16, {0x04, 0x22, 0x07, 0x0a, 0x2e, 0x30, 0x25, 0x2a,
                    0x28, 0x26, 0x2e, 0x3a, 0x00, 0x01, 0x03, 0x13}},
        {0xe1, 16, {0x04, 0x16, 0x06, 0x0d, 0x2d, 0x26, 0x23, 0x27,
                    0x27, 0x25, 0x2d, 0x3b, 0x00, 0x01, 0x04, 0x13}},
        {0x3a, 1, {0x05}},
        {0x29, 0, {0}},
    };
    spi_clock(LCD_CLOCK_DIV);
    GPIO_SetBits(GPIOG, LCD_POWER);
    GPIO_ResetBits(GPIOG, LCD_RST);
    d177_sleep_ms(1);
    GPIO_SetBits(GPIOG, LCD_RST);
    d177_sleep_ms(5);
    lcd_cmd(0x11, NULL, 0);
    d177_sleep_ms(120);
    for (unsigned i = 0; i < sizeof(setup) / sizeof(*setup); ++i) {
        lcd_cmd(setup[i].cmd, setup[i].params, setup[i].count);
    }
    GPIO_SetBits(GPIOH, LCD_BACKLIGHT);
}

void d177_lcd_begin_frame(void)
{
    const uint8_t cols[] = {0, 0, 0, D177_LCD_WIDTH - 1};
    const uint8_t rows[] = {0, 0, 0, D177_LCD_HEIGHT - 1};
    spi_clock(LCD_CLOCK_DIV);
    lcd_cmd(0x2a, cols, sizeof(cols));
    lcd_cmd(0x2b, rows, sizeof(rows));
    lcd_cmd(0x2c, NULL, 0);
    GPIO_SetBits(GPIOG, LCD_DC);
    GPIO_ResetBits(GPIOG, LCD_CS);
}

void d177_lcd_write_row(const uint8_t *pixels, unsigned stride, const uint16_t *palette)
{
    for (unsigned x = 0; x < D177_LCD_WIDTH; ++x) {
        const uint16_t color = palette[*pixels];
        pixels += stride;
        spi_exchange(color >> 8);
        spi_exchange(color);
    }
}

void d177_lcd_end_frame(void)
{
    GPIO_SetBits(GPIOG, LCD_CS);
}
