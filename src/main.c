#include "d177.h"

#include <string.h>

#define WHX_HEADER_SIZE 36u
#define WHX_NAME_SIZE 12u
#define WHX_MAX_SIZE (1u << 24)
#define WHX_OFFSET_MASK (WHX_MAX_SIZE - 1u)

struct whx_probe {
    uint32_t directory_end;
    uint32_t demo_offset;
    uint32_t demo_length;
};

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool probe_whx(struct whx_probe *probe)
{
    static const uint8_t demo_name[10] = "demo1";
    uint8_t header[WHX_HEADER_SIZE];
    if (!d177_flash_read(0, header, sizeof(header)) || memcmp(header, "IWHX", 4)) {
        return false;
    }
    const uint32_t lumps = le32(header + 4);
    const uint32_t table = le32(header + 8);
    const uint32_t size = le32(header + 12);
    const unsigned names = header[34] | ((unsigned)header[35] << 8);
    if (table != WHX_HEADER_SIZE || size < table + 4 || size > WHX_MAX_SIZE ||
        lumps == 0 || lumps >= (size - table) / 4) {
        return false;
    }
    const uint32_t names_start = table + 4 * (lumps + 1);
    if (names > (size - names_start) / WHX_NAME_SIZE) {
        return false;
    }
    probe->directory_end = names_start + names * WHX_NAME_SIZE;

    for (unsigned i = 0; i < names; ++i) {
        uint8_t entry[WHX_NAME_SIZE];
        if (!d177_flash_read(names_start + i * WHX_NAME_SIZE, entry, sizeof(entry))) {
            return false;
        }
        if (memcmp(entry, demo_name, sizeof(demo_name))) {
            continue;
        }
        const unsigned index = entry[10] | ((unsigned)entry[11] << 8);
        uint8_t offsets[8];
        if (index >= lumps || !d177_flash_read(table + 4 * index, offsets, sizeof(offsets))) {
            return false;
        }
        const uint32_t packed = le32(offsets);
        const uint32_t start = packed & WHX_OFFSET_MASK;
        const uint32_t end = le32(offsets + 4) & WHX_OFFSET_MASK;
        const uint32_t padding = packed >> 30;
        if (start < probe->directory_end || end > size || end <= start + padding) {
            return false;
        }
        probe->demo_offset = start;
        probe->demo_length = end - start - padding;
        return true;
    }
    return false;
}

static bool flash_digest(uint32_t offset, uint32_t length, uint32_t *digest)
{
    uint8_t block[256];
    uint32_t hash = 2166136261u;
    while (length) {
        const size_t n = length < sizeof(block) ? length : sizeof(block);
        if (!d177_flash_read(offset, block, n)) {
            return false;
        }
        for (size_t i = 0; i < n; ++i) {
            hash = (hash ^ block[i]) * 16777619u;
        }
        offset += n;
        length -= n;
    }
    *digest = hash;
    return true;
}

static void draw_pattern(void)
{
    static const uint16_t palette[] = {0xf800, 0x07e0, 0x001f, 0xffff, 0x0000};
    uint8_t row[D177_LCD_WIDTH];
    d177_lcd_begin_frame();
    for (unsigned y = 0; y < D177_LCD_HEIGHT; ++y) {
        if (y < 8) {
            memset(row, 3, sizeof(row));
        } else if (y == D177_LCD_HEIGHT - 8) {
            memset(row, 4, sizeof(row));
        } else if (y == 8) {
            memset(row, 0, 48);
            memset(row + 48, 1, 64);
            memset(row + 112, 2, 48);
        }
        d177_lcd_write_row(row, 1, palette);
    }
    d177_lcd_end_frame();
}

static void run_probe(void)
{
    struct whx_probe whx;
    uint32_t directory_hash, demo_hash;

    d177_uart_puts("SimpleDoom D177 JEDEC=");
    d177_uart_hex(d177_flash_jedec());
    d177_uart_puts("\r\n");
    if (!probe_whx(&whx) || !flash_digest(0, whx.directory_end, &directory_hash)) {
        d177_uart_puts("ERROR: expected a WHX archive with DEMO1 at SPI flash offset 0\r\n");
        return;
    }
    d177_uart_puts("IWHX directory length=");
    d177_uart_hex(whx.directory_end);
    d177_uart_puts(" fnv1a=");
    d177_uart_hex(directory_hash);
    d177_uart_puts("\r\n");

    d177_lcd_init();
    draw_pattern();

    if (!flash_digest(whx.demo_offset, whx.demo_length, &demo_hash)) {
        d177_uart_puts("ERROR: DEMO1 read failed\r\n");
        return;
    }
    d177_uart_puts("DEMO1 offset=");
    d177_uart_hex(whx.demo_offset);
    d177_uart_puts(" length=");
    d177_uart_hex(whx.demo_length);
    d177_uart_puts(" fnv1a=");
    d177_uart_hex(demo_hash);
    d177_uart_puts("\r\n");
}

int main(void)
{
    d177_init();
    run_probe();
    for (;;) {}
}
