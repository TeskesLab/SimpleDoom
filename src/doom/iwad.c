#include "d177.h"

#include <string.h>

#include "i_system.h"
#include "w_file.h"
#include "z_zone.h"

#ifdef SIMPLEDOOM_PROFILE
#include "profile.h"
#endif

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
    if (!d177_flash_read(0, header, sizeof(header))) {
        I_Error("SPI NOR read failed at IWAD header");
    }
    if (memcmp(header, "IWAD", 4)) {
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

static bool read_nor(unsigned int offset, void *buffer, size_t length)
{
#ifdef SIMPLEDOOM_PROFILE
    const uint32_t start = d177_profile_timer();
#endif
    if (!d177_flash_read(offset, buffer, length)) {
        return false;
    }
#ifdef SIMPLEDOOM_PROFILE
    d177_profile_wad_read(length, start - d177_profile_timer());
#endif
    return true;
}

#ifdef SIMPLEDOOM_WAD_CACHE
enum {
    SMALL_CACHE_BYTES = 7 * 1024,
    LARGE_CACHE_BYTES = 9 * 1024,
    ADMISSION_SLOTS = 32,
};

/* Keep exact read ranges outside Doom's zone. The size classes let
 * large texture patches and smaller lumps coexist. Admit on reuse
 * so a scan of cold lumps does not replace the resident entries. */
struct read_key {
    uint32_t offset, length;
};

static struct {
    uint8_t small[SMALL_CACHE_BYTES], large[LARGE_CACHE_BYTES];
    struct read_key keys[2], previous[ADMISSION_SLOTS];
} cache;

static bool same_read(struct read_key key, uint32_t offset, size_t length)
{
    return key.offset == offset && key.length == length;
}

static bool read_cached(uint32_t offset, void *buffer, size_t length)
{
    if (length > LARGE_CACHE_BYTES)
        return read_nor(offset, buffer, length);

    const unsigned slot = length > SMALL_CACHE_BYTES;
    struct read_key *const key = &cache.keys[slot];
    uint8_t *const data = slot ? cache.large : cache.small;
    if (same_read(*key, offset, length)) {
        memcpy(buffer, data, length);
        return true;
    }

    if (!read_nor(offset, buffer, length))
        return false;

    const uint32_t hash = offset ^ (offset >> 7) ^ (offset >> 15) ^ length;
    struct read_key *const previous = &cache.previous[hash % ADMISSION_SLOTS];
    if (!key->length || same_read(*previous, offset, length)) {
        memcpy(data, buffer, length);
        *key = (struct read_key){offset, length};
        previous->length = 0;
    } else {
        *previous = (struct read_key){offset, length};
    }
    return true;
}
#endif

static size_t read_iwad(wad_file_t *file, unsigned int offset, void *buffer, size_t length)
{
    if (!length || offset > file->length || length > file->length - offset)
        return 0;
#ifdef SIMPLEDOOM_WAD_CACHE
    return read_cached(offset, buffer, length) ? length : 0;
#else
    return read_nor(offset, buffer, length) ? length : 0;
#endif
}

/* This is the only file provider in the firmware. Keep .mapped NULL so
 * Doom's zone cache owns lump data and its lifetime. */
wad_file_class_t stdc_wad_file = {open_iwad, close_iwad, read_iwad};

boolean __wrap_M_FileExists(char *path)
{
    return iwad_length != 0 && strcmp(path, "doom1.wad") == 0;
}
