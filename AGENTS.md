# SimpleDoom

Run Doom as bare-metal firmware on the PAX D177 (MegaHunt MH1903: 1 MiB internal flash, 1 MiB RAM). The first milestone is Doom running in `mhemu` on the `d177` profile. The final target is the physical terminal. Report emulator results and hardware results separately.

## Porting decisions

- The D177 game build uses [DoomGeneric](https://github.com/ozkl/doomgeneric). Its software renderer and unmapped WAD cache work without XIP. [rp2040-doom](https://github.com/kilograham/rp2040-doom) is a memory-optimization reference, not the engine dependency: its packed fast path retains pointers into mapped flash and its renderer relies on Pico hardware. Keep upstream license notices and do not bundle game assets.
- Start board bring-up from [d177-crasharalho](https://github.com/racerxdl/d177-crasharalho). Its `platformio.ini` selects `racerxdl/platformio-air105`, board `mh1903`, framework `baremetal`. Its `src/main.cpp` drives a 160×128 ST7735 over SPIM3 and sends RGB565 high byte first. Use its image as a reference for orientation and color, not its byte-at-a-time transfers as a game performance target.
- Budget the whole 1 MiB, not just Doom's allocator. Check the linker map for static data and buffers; measure peak arena and stack use during level loading and play. One full-panel RGB565 buffer costs 40 KiB. Try palette conversion a row at a time before reserving a second framebuffer.
- The terminal also has external SPI flash; its capacity is not specified. No existing regions need preservation on the project unit. Confirm the flash layout and read paths before placing code and level data. Do not assume the CPU can dereference a pointer into external flash.

## Development and verification

- Use a local `mhemu` checkout **read-only**. The D177 profile models the shared SPI bus, GPIO keypad, and PWM buzzer. Report emulator issues to its maintainer; do not patch that checkout or add emulator-only I/O to the firmware.
- For a known display baseline, follow `mhemu/README.md`: run `go run ./cmd -machine d177` in the emulator's documented environment, without `-boot-rom`, and load the **Crasharalho** `firmware.bin` at offset `0x1000`. That offset is for the reference image. Check SimpleDoom's own link/load layout before loading it.
- Verify a repeatable level or demo in the D177 profile. Check frame orientation, palette, game-tick progression, and held movement and fire together. Use the physical unit to confirm LCD throughput, input and sound; emulator speed is not a hardware benchmark.

### Running Doom in mhemu

Build with `pio run -e d177` (GNU `patch` is required; on NixOS: `nix-shell -p platformio-core patch --run 'pio run -e d177'`). Start `mhemu` with `go run ./cmd -machine d177` without `-boot-rom`. In **Session setup**, load `.pio/build/d177/firmware.bin` at internal-flash offset `0x1000` (vectors at `0x01001000`). Select the raw shareware `DOOM1.WAD` as **Flash data**, then select **Apply** and **Start**. Do not use the `.whx` file with this build.

To obtain the IWAD, extract [id Software's Doom 1.9 shareware archive](https://www.gamers.org/pub/idgames/idstuff/doom/doom19s.zip) and run `cat DOOMS_19.1 DOOMS_19.2 > doom19s-inner.zip` and `unzip -j doom19s-inner.zip DOOM1.WAD` in the extraction directory. The resulting IWAD is 4,196,020 bytes; use external NOR large enough for it. The firmware reads it over SPIM3; it does not copy the entire file into RAM.

**Keypad:** `2`/`8` move, `4`/`6` turn, `5` fires, `0` opens/uses, Cancel opens the menu, Enter selects, and Clear toggles the automap. `1`/`3`/`7`/`9` select weapons 1–4. This build runs without audio or persistent saves.

The engine's 320×200 indexed framebuffer lives in a 576 KiB Doom zone. The LCD driver samples it directly to 160×120 RGB565 with four black rows above and below; it does not allocate an RGB565 framebuffer. UART0 logs startup and fatal errors at 115200 8N1.

Scene changes cut directly to the next frame. DoomGeneric's melt transition allocates full-screen snapshots and scratch space that do not fit with the level working set.

The first verified `mhemu` run entered E1M1 through the keypad menus. The firmware image was 299,200 bytes and `.data` plus `.bss` was 893,944 bytes, including the zone but not the linker-reserved heap and stack. No physical performance claim follows from this run.

### D177 bring-up image

Build with `pio run -e bringup` and direct-boot `.pio/build/bringup/firmware.bin` at the same internal-flash offset. For this diagnostic only, load the unmodified [`doom1.whx` from rp2040-doom `29a453c`](https://github.com/kilograham/rp2040-doom/blob/29a453c980918a03e40fc8b69b024e7a3bdb5dc2/doom1.whx) as external flash at offset zero.

The guest reads the WHX directory using standard SPI NOR `0x03`, sends an RGB565 test frame, then reads `DEMO1` to check that flash still works after LCD traffic. UART0 at 115200 8N1 logs the JEDEC ID without requiring a particular part. For that archive, expect `IWHX directory length=00001880 fnv1a=88fcc3e5` and `DEMO1 offset=000042f8 length=0000140e fnv1a=919c2242`. This image does not run the game or program external flash.

Both devices use SPIM3: NOR CS is PA5, LCD CS is PG14 (active low). Use the same bus in the emulator and on hardware; do not use a CPU alias as a substitute for serial reads. The board contract for later work is a GPIO matrix keypad and PWM6 on PG3 for sound.

## Hardware references

| Source | What to use |
| --- | --- |
| D177 course firmware | Working D177 course firmware. See `src/display.cpp`, `src/keypad.cpp` and `src/hal/hal_pins.hpp` for board behavior. Its `flash_fs.h` defines an 8 MiB course layout, not a SimpleDoom requirement. |
| MegaHunt chip research notes | Compiled chip research. Start with `mh1903/header_analysis.md`; use `mh1903/MH1903.svd` to locate registers and check its source notes before relying on a field. |
| MegaHunt peripheral reference | `MH1903 - English.pdf` describes the closely related MH1903S. Use it as a peripheral reference, but do not import its memory limits: the reference variant has 4 MiB internal flash and 640 KiB RAM. Check the package before using a pinout. |

Prefer measurements on the target D177, then the project's reverse-engineering notes in `mhdata`, over vendor datasheet claims. The maintainer reports that a MegaHunt technician said some published default values were deliberately incorrect. If initialization depends on a reset value, verify it on the D177 before the SDK changes it; an emulator reset value is not independent hardware evidence.
