#include "d177.h"

#include <string.h>

#include "i_system.h"
#include "w_file.h"
#include "z_zone.h"

static uint32_t iwad_length;
extern wad_file_class_t stdc_wad_file;

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void d177_iwad_init(void)
{
    const uint32_t jedec = d177_flash_jedec();
    const unsigned density = jedec & 0xff;
    if ((jedec >> 16) == 0 || (jedec >> 16) == 0xff || density < 16 || density > 24) {
        I_Error("Unsupported SPI NOR JEDEC ID: %06lx", (unsigned long)jedec);
    }
    const uint32_t capacity = 1u << density;

    uint8_t header[12];
    if (!d177_flash_read(0, header, sizeof(header)) || memcmp(header, "IWAD", 4)) {
        I_Error("Load raw DOOM1.WAD at external SPI flash offset zero");
    }
    const uint32_t count = le32(header + 4);
    const uint32_t directory = le32(header + 8);
    if (directory < sizeof(header) || directory > capacity ||
        count == 0 || count > (capacity - directory) / 16) {
        I_Error("IWAD directory outside SPI NOR");
    }
    iwad_length = directory + 16 * count;
}

static wad_file_t *open_iwad(char *path)
{
    if (!iwad_length || strcmp(path, "doom1.wad")) {
        return NULL;
    }
    wad_file_t *file = Z_Malloc(sizeof(*file), PU_STATIC, NULL);
    *file = (wad_file_t){&stdc_wad_file, NULL, iwad_length};
    return file;
}

static void close_iwad(wad_file_t *file)
{
    Z_Free(file);
}

static size_t read_iwad(wad_file_t *file, unsigned int offset, void *buffer, size_t length)
{
    if (offset > file->length || length > file->length - offset ||
        !d177_flash_read(offset, buffer, length)) {
        return 0;
    }
    return length;
}

/* This is the only file provider in the firmware. Keep .mapped NULL so
 * Doom's zone cache owns lump data and its lifetime. */
wad_file_class_t stdc_wad_file = {open_iwad, close_iwad, read_iwad};

boolean __wrap_M_FileExists(char *path)
{
    return iwad_length != 0 && strcmp(path, "doom1.wad") == 0;
}
