#include "d177.h"

#include "air105.h"
#include "air105_spi.h"
#include "sysc.h"
#include "uart.h"

#ifdef SIMPLEDOOM_BUZZER
#include "doom/buzzer.h"
#endif

#ifdef SIMPLEDOOM_PROBE_BAUD1
#include <string.h>
static void probe_baud1(void);
#endif

#define FLASH_CS GPIO_Pin_5
#define LCD_RST GPIO_Pin_13
#define LCD_CS GPIO_Pin_14
#define LCD_DC GPIO_Pin_15
#define LCD_POWER GPIO_Pin_4
#define LCD_BACKLIGHT GPIO_Pin_8
#define FLASH_ADDRESS_SPACE (1u << 24)
#ifndef SIMPLEDOOM_NOR_DIV
#define SIMPLEDOOM_NOR_DIV SPI_BaudRatePrescaler_4
#endif
#ifndef SIMPLEDOOM_LCD_DIV
#define SIMPLEDOOM_LCD_DIV SPI_BaudRatePrescaler_4 /* 42 MHz PCLK / 4 = 10.5 MHz. */
#endif

#ifdef SIMPLEDOOM_NOR_DMA
enum {
    SPIM3_RX_REQUEST = 0x11, /* MH1903 BGA169 SYSCTRL DMA request selector. */
    NOR_DMA_CHANNEL = 1u << 0,
    NOR_DMA_WRITE_ENABLE = NOR_DMA_CHANNEL << 8,
    NOR_DMA_MAX_BYTES = 0xfff, /* DMA CTL_H.BLOCK_TS is a 12-bit beat count. */
    DMA_CTL_IRQ_STATUS = 1u << 0,
    DMA_CTL_FIXED_SOURCE = 2u << 9,
    DMA_CTL_PERIPHERAL_TO_MEMORY = 2u << 20,
    DMA_CFG_SOFTWARE_DESTINATION = 1u << 10,
};

static void nor_dma_init(void)
{
    SYSCTRL->CG_CTRL2 |= SYSCTRL_AHBPeriph_DMA;
    const uint32_t reset_lock = SYSCTRL->LOCK_R;
    SYSCTRL->LOCK_R = reset_lock & ~SYSCTRL_DMA_RESET;
    SYSCTRL->SOFT_RST2 = SYSCTRL_DMA_RESET;
    SYSCTRL->LOCK_R = reset_lock;
    SYSCTRL->DMA_CHAN = (SYSCTRL->DMA_CHAN & ~SYSCTRL_PHER_CTRL_DMA_CH0_IF_Mask)
                      | (SPIM3_RX_REQUEST << SYSCTRL_PHER_CTRL_DMA_CH0_IF_Pos);
    DMA->MaskTfr_L = NOR_DMA_WRITE_ENABLE;
    DMA->MaskBlock_L = NOR_DMA_WRITE_ENABLE;
    DMA->MaskSrcTran_L = NOR_DMA_WRITE_ENABLE;
    DMA->MaskDstTran_L = NOR_DMA_WRITE_ENABLE;
    DMA->MaskErr_L = NOR_DMA_WRITE_ENABLE;
    /* Byte beats, fixed SSI source, incrementing RAM destination. SRC_PER
     * and LLP are zero after reset; no other peripheral uses the DMAC. */
    DMA_Channel_0->SAR_L = (uintptr_t)&SPIM3->DR;
    DMA_Channel_0->CTL_L = DMA_CTL_IRQ_STATUS | DMA_CTL_FIXED_SOURCE
                         | DMA_CTL_PERIPHERAL_TO_MEMORY;
    DMA_Channel_0->CFG_L = DMA_CFG_SOFTWARE_DESTINATION;
    DMA->DmaCfgReg_L = 1;
    SPIM3->DMARDLR = 0; /* Request each byte, including the last one. */
}
#endif

#ifdef SIMPLEDOOM_NOR_VERIFY
static bool verify_nor(void);
#endif

static volatile uint32_t tick_ms;
static uint32_t cycles_per_ms;

void SysTick_Handler(void)
{
    ++tick_ms;
#ifdef SIMPLEDOOM_BUZZER
    d177_buzzer_tick();
#endif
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
#ifdef SIMPLEDOOM_CLOCK255
    /* Set the dividers before raising the PLL, then select undivided HCLK
     * at the resulting 102 MHz core rate. */
    SYSCTRL_PLLDivConfig(SYSCTRL_PLL_Div2);
    SYSCTRL_HCLKConfig(SYSCTRL_HCLK_Div2);
    SYSCTRL_PCLKConfig(SYSCTRL_PCLK_Div2);
    SYSCTRL_PLLConfig(SYSCTRL_PLL_204MHz);
    SYSCTRL_HCLKConfig(SYSCTRL_HCLK_Div_None);
#else
    SYSCTRL_PLLConfig(SYSCTRL_PLL_168MHz);
    SYSCTRL_PLLDivConfig(SYSCTRL_PLL_Div2);
    SYSCTRL_HCLKConfig(SYSCTRL_HCLK_Div_None);
    SYSCTRL_PCLKConfig(SYSCTRL_PCLK_Div2);
#endif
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
    GPIO_ResetBits(GPIOH, LCD_BACKLIGHT);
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
    spi.SPI_BaudRatePrescaler = SIMPLEDOOM_NOR_DIV;
    SPI_Init(SPIM3, &spi);
#ifdef SIMPLEDOOM_NOR_DMA
    nor_dma_init();
#endif
    SPI_Cmd(SPIM3, ENABLE);
    d177_sleep_ms(10);
#ifdef SIMPLEDOOM_PROBE_BAUD1
    probe_baud1();
#endif
#ifdef SIMPLEDOOM_NOR_VERIFY
    if (!verify_nor()) {
        for (;;)
            __WFI();
    }
#endif
#ifdef SIMPLEDOOM_CLOCK255
    d177_uart_puts("clock255 cpu_hz=0x");
    d177_uart_hex(clocks.CPU_Frequency);
    d177_uart_puts(" hclk_hz=0x");
    d177_uart_hex(clocks.HCLK_Frequency);
    d177_uart_puts(" pclk_hz=0x");
    d177_uart_hex(clocks.PCLK_Frequency);
    d177_uart_puts("\r\n");
#endif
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

#ifdef SIMPLEDOOM_KEY_TRACE
static uint16_t probe_keypad_row(unsigned row)
{
    const uint16_t pin = 1u << row;
    GPIOH->OEN &= ~pin;
    keypad_settle();
    const uint16_t columns = ~GPIO_ReadInputData(GPIOF) & 0x1ff0;
    GPIOH->OEN |= pin;
    return columns;
}

void d177_probe_keypad(void)
{
    static const char labels[] = "123456789C0EX";
    uint16_t baseline[8];
    gpio_config(GPIOH, 0xff, GPIO_Mode_IN_FLOATING, GPIO_Remap_1);
    GPIO_ResetBits(GPIOH, 0xff);
    gpio_config(GPIOF, 0x1ff0, GPIO_Mode_IPU, GPIO_Remap_1);
    d177_uart_puts("KEYPROBE ready: C=Cancel E=Enter X=Clear\r\n");
    for (unsigned row = 0; row < 8; ++row)
        baseline[row] = probe_keypad_row(row);
    for (unsigned key = 0; key < sizeof(labels) - 1; ++key) {
        char name[] = {labels[key], '\0'};
        d177_uart_puts("KEYPROBE press ");
        d177_uart_puts(name);
        d177_uart_puts("\r\n");
        const uint32_t start = tick_ms;
        uint16_t contacts[8] = {0};
        while (tick_ms - start < 10000) {
            for (unsigned row = 0; row < 8; ++row)
                contacts[row] |= probe_keypad_row(row) & ~baseline[row];
            d177_sleep_ms(10);
        }
        d177_uart_puts("KEYPROBE result ");
        d177_uart_puts(name);
        for (unsigned row = 0; row < 8; ++row) {
            if (contacts[row]) {
                d177_uart_puts(" PH");
                uart_putc('0' + row);
                d177_uart_puts(" PFmask=");
                d177_uart_hex(contacts[row]);
            }
        }
        d177_uart_puts("\r\n");
    }
    d177_uart_puts("KEYPROBE done\r\n");
}
#endif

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
    spi_clock(SIMPLEDOOM_NOR_DIV);
    GPIO_ResetBits(GPIOA, FLASH_CS);
    spi_exchange(0x9f);
    for (unsigned i = 0; i < 3; ++i) {
        id = (id << 8) | spi_exchange(0);
    }
    GPIO_SetBits(GPIOA, FLASH_CS);
    return id;
}

#ifdef SIMPLEDOOM_NOR_DMA
static bool nor_dma_read(uint32_t offset, uint8_t *out, size_t length, uint32_t divider)
{
    const uint32_t ctrl = SPIM3->CTRLR0;
    SPIM3->SSIENR = 0;
    SPIM3->SER = 0;
    SPIM3->BAUDR = divider;
    SPIM3->CTRLR0 = ctrl | SPI_Direction_EEPROM_Read;
    SPIM3->CTRLR1 = length - 1;
    (void)SPIM3->RXOICR;
    DMA->ClearTfr_L = NOR_DMA_CHANNEL;
    DMA->ClearErr_L = NOR_DMA_CHANNEL;
    DMA_Channel_0->DAR_L = (uintptr_t)out;
    DMA_Channel_0->CTL_H = length;
    __DMB(); /* Order prior CPU accesses to out before DMA owns it. */
    DMA->ChEnReg_L = NOR_DMA_WRITE_ENABLE | NOR_DMA_CHANNEL;

    /* Queue the command before selecting the internal slave, so there
     * are no gaps or dummy bytes between the preamble and the payload. */
    SPIM3->DMACR = SPI_DMACR_RDMAE_Mask;
    SPIM3->SSIENR = 1;
    SPIM3->DR = 0x03;
    SPIM3->DR = offset >> 16 & 0xff;
    SPIM3->DR = offset >> 8 & 0xff;
    SPIM3->DR = offset & 0xff;
    GPIO_ResetBits(GPIOA, FLASH_CS);
    SPIM3->SER = SPI_NSS_0;

    const uint32_t start = tick_ms;
    bool done = false;
    do {
        if ((DMA->RawErr_L & NOR_DMA_CHANNEL) || (SPIM3->RISR & SPI_RISR_RXOIR))
            break;
        if ((DMA->RawTfr_L & NOR_DMA_CHANNEL) && !(SPIM3->SR & SPI_SR_BUSY)) {
            done = true;
            break;
        }
    } while (tick_ms - start < 10); /* 4095 bytes take < 4 ms at 10.5 MHz. */

    SPIM3->DMACR = 0;
    SPIM3->SSIENR = 0;
    GPIO_SetBits(GPIOA, FLASH_CS);
    if (!done)
        nor_dma_init(); /* Stop this channel before returning its buffer. */
    SPIM3->CTRLR0 = ctrl;
#ifdef SIMPLEDOOM_PROBE_BAUD1
    if (divider != SIMPLEDOOM_NOR_DIV)
        SPIM3->BAUDR = SIMPLEDOOM_NOR_DIV;
#endif
    SPIM3->SER = SPI_NSS_0;
    SPIM3->SSIENR = 1;
    __DMB(); /* DMA writes must be visible before the caller reads out. */
    return done;
}
#endif

bool d177_flash_read(uint32_t offset, void *dest, size_t length)
{
    if (offset > FLASH_ADDRESS_SPACE || length > FLASH_ADDRESS_SPACE - offset) {
        return false;
    }
    if (!length) {
        return true;
    }
    uint8_t *out = dest;
#ifdef SIMPLEDOOM_NOR_DMA
    do {
        const size_t count = length < NOR_DMA_MAX_BYTES ? length : NOR_DMA_MAX_BYTES;
        if (!nor_dma_read(offset, out, count, SIMPLEDOOM_NOR_DIV))
            return false;
        length -= count;
        offset += count;
        out += count;
    } while (length);
#else
    spi_clock(SIMPLEDOOM_NOR_DIV);
    GPIO_ResetBits(GPIOA, FLASH_CS);
    spi_exchange(0x03);
    spi_exchange(offset >> 16);
    spi_exchange(offset >> 8);
    spi_exchange(offset);
    while (length--) {
        *out++ = spi_exchange(0);
    }
    GPIO_SetBits(GPIOA, FLASH_CS);
#endif
    return true;
}

#ifdef SIMPLEDOOM_PROBE_BAUD1
static bool probe_jedec(uint32_t divider, uint32_t *latched, uint32_t *id)
{
    SPIM3->SSIENR = 0;
    SPIM3->BAUDR = divider;
    *latched = SPIM3->BAUDR;
    SPIM3->SSIENR = 1;
    GPIO_ResetBits(GPIOA, FLASH_CS);
    const uint32_t start = tick_ms;
    unsigned i = 0;
    *id = 0;
    while (i < 4) {
        SPIM3->DR = i ? 0 : 0x9f;
        while (!(SPIM3->SR & SPI_SR_RFNE) && tick_ms - start < 5) {}
        if (!(SPIM3->SR & SPI_SR_RFNE))
            break;
        const uint8_t reply = SPIM3->DR;
        if (i++)
            *id = (*id << 8) | reply;
    }
    SPIM3->SSIENR = 0;
    GPIO_SetBits(GPIOA, FLASH_CS);
    SPIM3->BAUDR = SIMPLEDOOM_NOR_DIV;
    SPIM3->SSIENR = 1;
    return i == 4;
}

static uint32_t probe_core_cycles(void)
{
    uint32_t ms, down;
    do {
        ms = tick_ms;
        down = SysTick->VAL;
    } while (ms != tick_ms);
    return ms * cycles_per_ms - down;
}

static void probe_baud1(void)
{
    uint32_t base_latched, base_id, odd_latched, odd_id;
    const bool base_ok = probe_jedec(SIMPLEDOOM_NOR_DIV, &base_latched, &base_id);
    const bool odd_ok = probe_jedec(1, &odd_latched, &odd_id);
    d177_uart_puts("BAUDR probe div2=");
    d177_uart_hex(base_latched);
    d177_uart_puts(base_ok ? " jedec=" : " no_rx id=");
    d177_uart_hex(base_id);
    d177_uart_puts(" div1=");
    d177_uart_hex(odd_latched);
    d177_uart_puts(odd_ok ? " jedec=" : " no_rx id=");
    d177_uart_hex(odd_id);
    d177_uart_puts("\r\n");

    if (base_ok && odd_ok && base_id == odd_id && base_id != 0 && base_id != 0xffffff) {
        uint8_t reference[1024], trial[sizeof(reference)];
        uint32_t times[2] = {0};
        bool same = true;
        for (uint32_t offset = 0; same && offset < 64 * sizeof(reference); offset += sizeof(reference)) {
            const uint32_t start = probe_core_cycles();
            same = nor_dma_read(offset, reference, sizeof(reference), SIMPLEDOOM_NOR_DIV);
            times[0] += probe_core_cycles() - start;
            if (!same)
                break;
            const uint32_t trial_start = probe_core_cycles();
            same = nor_dma_read(offset, trial, sizeof(trial), 1);
            times[1] += probe_core_cycles() - trial_start;
            same = same && memcmp(reference, trial, sizeof(reference)) == 0;
        }
        d177_uart_puts(same ? "BAUDR 64 KiB match div2_cycles=" : "BAUDR DMA mismatch div2_cycles=");
        d177_uart_hex(times[0]);
        d177_uart_puts(" div1_cycles=");
        d177_uart_hex(times[1]);
        d177_uart_puts("\r\n");
    }
    d177_uart_puts("BAUDR restored=");
    d177_uart_hex(SPIM3->BAUDR);
    d177_uart_puts("\r\n");
}
#endif

#ifdef SIMPLEDOOM_NOR_VERIFY
static bool compare_nor(uint32_t offset, size_t count, unsigned align)
{
    static uint8_t buffer[NOR_DMA_MAX_BYTES + 9];
    uint8_t *out = buffer + 1 + align;
    out[-1] = 0x53;
    out[count] = 0xac;
    if (!d177_flash_read(offset, out, count) || out[-1] != 0x53 || out[count] != 0xac)
        return false;

    spi_clock(SPI_BaudRatePrescaler_4);
    GPIO_ResetBits(GPIOA, FLASH_CS);
    spi_exchange(0x03);
    spi_exchange(offset >> 16);
    spi_exchange(offset >> 8);
    spi_exchange(offset);
    bool match = true;
    for (size_t i = 0; i < count; ++i)
        match &= out[i] == spi_exchange(0);
    GPIO_SetBits(GPIOA, FLASH_CS);
    return match;
}

static bool verify_nor(void)
{
    static const size_t edges[] = {1, 2, 3, 15, 16, 17, 255, 256, 257, 4094, 4095, 4096, 4097};
    for (unsigned i = 0; i < sizeof(edges) / sizeof(*edges); ++i) {
        if (!compare_nor(0xff01 + i, edges[i], i & 3)) {
            d177_uart_puts("NOR DMA failed at edge length 0x");
            d177_uart_hex(edges[i]);
            d177_uart_puts("\r\n");
            return false;
        }
    }
    const uint32_t size = 4196020;
    for (uint32_t offset = 0; offset < size;) {
        const size_t count = size - offset < 4097 ? size - offset : 4097;
        if (!compare_nor(offset, count, offset & 3)) {
            d177_uart_puts("NOR DMA failed at offset 0x");
            d177_uart_hex(offset);
            d177_uart_puts("\r\n");
            return false;
        }
        offset += count;
    }
    d177_uart_puts("NOR DMA verified: 0x");
    d177_uart_hex(size);
    d177_uart_puts(" bytes and edge cases\r\n");
    return true;
}
#endif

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
    };
    spi_clock(SIMPLEDOOM_LCD_DIV);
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
    d177_lcd_begin_frame();
    for (unsigned i = 0; i < 2u * D177_LCD_WIDTH * D177_LCD_HEIGHT; ++i) {
        spi_exchange(0);
    }
    d177_lcd_end_frame();
    lcd_cmd(0x29, NULL, 0);
    GPIO_SetBits(GPIOH, LCD_BACKLIGHT);
}

void d177_lcd_begin_frame(void)
{
    const uint8_t cols[] = {0, 0, 0, D177_LCD_WIDTH - 1};
    const uint8_t rows[] = {0, 0, 0, D177_LCD_HEIGHT - 1};
    spi_clock(SIMPLEDOOM_LCD_DIV);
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
