# SimpleDoom

Run Doom as bare-metal firmware on the PAX D177 (MegaHunt MH1903: 1 MiB internal flash, 1 MiB RAM). The first milestone is Doom running in `mhemu` on the `d177` profile. The final target is the physical terminal. Report emulator results and hardware results separately.

Keep an article-ready record of verified milestones, failed experiments, and measurements in [the development log](docs/progress.md).

## Porting decisions

- The D177 game build uses [DoomGeneric](https://github.com/ozkl/doomgeneric). Its software renderer and unmapped WAD cache work without XIP. [rp2040-doom](https://github.com/kilograham/rp2040-doom) is a memory-optimization reference, not the engine dependency: its packed fast path retains pointers into mapped flash and its renderer relies on Pico hardware. Keep upstream license notices and do not bundle game assets.
- Start board bring-up from [d177-crasharalho](https://github.com/racerxdl/d177-crasharalho). Its `platformio.ini` selects `racerxdl/platformio-air105`, board `mh1903`, framework `baremetal`. Its `src/main.cpp` drives a 160×128 ST7735 over SPIM3 and sends RGB565 high byte first. Use its image as a reference for orientation and color, not its byte-at-a-time transfers as a game performance target.
- Budget the whole 1 MiB, not just Doom's allocator. Check the linker map for static data and buffers; measure peak arena and stack use during level loading and play. One full-panel RGB565 buffer costs 40 KiB. Try palette conversion a row at a time before reserving a second framebuffer.
- The project unit has an XMC25Q64 external SPI NOR (3.3 V, 64 Mbit / 8 MiB), as identified by the maintainer. The raw shareware WAD fits at offset zero, and no existing regions need preservation on this unit. Use a 3.3 V programmer with 3.3 V I/O. For in-circuit programming, prevent the programmer from back-powering the board and keep the MCU off the shared SPI bus. Do not assume the CPU can dereference a pointer into external flash.

## Development and verification

- Use a local `mhemu` checkout **read-only**. The D177 profile models the shared SPI bus, GPIO keypad, and PWM buzzer. Report emulator issues to its maintainer; do not patch that checkout or add emulator-only I/O to the firmware.
- For a known display baseline, follow `mhemu/README.md`: run `go run ./cmd -machine d177` in the emulator's documented environment, without `-boot-rom`, and load the **Crasharalho** `firmware.bin` at offset `0x1000`. That offset is for the reference image. Check SimpleDoom's own link/load layout before loading it.
- Verify a repeatable level or demo in the D177 profile. Check frame orientation, palette, game-tick progression, and held movement and fire together. Use the physical unit to confirm LCD throughput, input and sound; emulator speed is not a hardware benchmark.

### Running Doom in mhemu

Build with `pio run -e d177` (GNU `patch` is required; on NixOS: `nix-shell -p platformio-core patch --run 'pio run -e d177'`). Start `mhemu` with `go run ./cmd -machine d177` without `-boot-rom`. In **Session setup**, load `.pio/build/d177/firmware.bin` at internal-flash offset `0x1000` (vectors at `0x01001000`). Select the raw shareware `DOOM1.WAD` as **Flash data**, then select **Apply** and **Start**. Do not use the `.whx` file with this build.

To obtain the IWAD, extract [id Software's Doom 1.9 shareware archive](https://www.gamers.org/pub/idgames/idstuff/doom/doom19s.zip) and run `cat DOOMS_19.1 DOOMS_19.2 > doom19s-inner.zip` and `unzip -j doom19s-inner.zip DOOM1.WAD` in the extraction directory. The resulting IWAD is 4,196,020 bytes; use external NOR large enough for it. The firmware reads it over SPIM3; it does not copy the entire file into RAM.

**Keypad:** `2`/`8` move, `4`/`6` turn, `5` fires, `0` opens/uses, Cancel opens the menu, Enter selects, and Clear toggles the automap. `1`/`3`/`7`/`9` select weapons 1–4.

The engine's 320×200 indexed framebuffer lives in a 576 KiB Doom zone. The LCD driver clears the panel before enabling the backlight, then samples the game to 160×120 RGB565 with four black rows above and below. It does not allocate an RGB565 framebuffer. UART0 logs startup and Doom errors at 115200 8N1; keep the uploader's serial port open after reset to capture those logs.

The buzzer uses TIMM0 PWM6/PG3. Effects use the IWAD's original PC-speaker (`DP*`) tones. Music uses one melodic note at a time from the IWAD's MUS scores, without percussion; effects take over the buzzer while the score keeps time. Persistent saves are not supported.

Scene changes cut directly to the next frame. DoomGeneric's melt transition allocates full-screen snapshots and scratch space that do not fit with the level working set.

The Doom zone allocator checks the full reclaimable span around its search start. The original allocator could miss a purgable texture-cache block immediately before the search start and fail despite sufficient contiguous RAM.

The first verified `mhemu` run entered E1M1 through the keypad menus. The firmware image was 299,200 bytes and `.data` plus `.bss` was 893,944 bytes, including the zone but not the linker-reserved heap and stack. No physical performance claim follows from this run.

The physical D177 reboots automatically after UART upload. Its keypad mapping is [not yet complete](docs/progress.md#2026-12-04--physical-keypad-discrepancy); use the built-in demo to verify audio without keypad input.

### Measuring frame pacing on hardware

Build `d177-profile` instead of `d177`. After upload, leave the keypad alone and capture UART0 at 115200 8N1 through at least one built-in demo. Compare `perf` windows in the same demo and map. `sim_ms` measures `TryRunTics`, `lcd_ms` measures LCD conversion and transfer, and `other_ms` is the remainder, including software rendering. `max_ms` is the longest game-loop iteration. `wad_reads` and `wad_bytes` count external IWAD reads; `wad_ms` measures their total time on a free-running TIMM0 channel, and `wad_sim_ms` is the portion already included in `sim_ms`. Subtract `wad_ms - wad_sim_ms` from `other_ms` to estimate time outside simulation, display, and NOR reads.

For the NOR experiment, build `d177-profile-dma` (10.5 MHz NOR) or `d177-profile-dma21` (21 MHz NOR). Both use the 10.5 MHz LCD clock. On boot, these images compare all 4,196,020 shareware IWAD bytes against polled reads at 10.5 MHz, with extra checks at FIFO and DMA block boundaries. Failure stops startup and reports the failing offset or edge length on UART; capture `NOR DMA verified` before using the timings. `d177` and `d177-profile` keep the polled driver.

To test an LCD clock outside the panel's quoted specification, build `d177-profile-lcd21`. It keeps NOR DMA at 21 MHz and changes only the LCD clock to 21 MHz. Compare its `lcd_ms` and frame rate with `d177-profile-dma21`, and inspect the physical panel for corruption; UART timing cannot detect LCD pixel errors.

Build `d177-profile-wadtrace` to diagnose E1M5 stalls on the same 21 MHz LCD and NOR configuration. It logs the first demo frame past each WAD traffic threshold (256 KiB, 1 MiB, 2 MiB). `wadtrace` reports read volume, same-frame rereads, zone purges, and reads during composite builds; `wadlump` ranks eight lumps by bytes read. This image uses extra RAM and logs over UART; use `d177-profile-lcd21` for uninstrumented frame pacing.

Build `d177-profile-wadcache` to test a 16 KiB read cache outside Doom's zone. It keeps the same 21 MHz clocks as `d177-profile-lcd21`. In both builds, `wad_reads`, `wad_bytes`, and `wad_ms` measure actual NOR transfers, not requests satisfied in RAM. Compare E1M5 windows at the same demo progress.

Build `d177-profile-render` to profile the late E1M5 scene with the WAD cache active. Each `render` line reports the slowest sampled frame in a roughly 30-tic interval: NOR wait, composite builds excluding NOR, BSP traversal and opaque-wall work excluding both, floors and ceilings, masked walls and sprites, and remaining view setup. Timing bins exclude LCD and simulation except that `nor_ms` includes all NOR reads in the measured iteration.

Build `d177-profile-baud1` to test the undocumented SPIM3 divider value `1`. It tries read-only JEDEC commands at both settings and logs the register readback. If both JEDEC IDs match, it also compares 64 KiB of NOR data and reports transfer cycles. The probe restores `/2` before the ordinary IWAD verification and Doom startup.

Build `d177-profile-clock255` to test 102 MHz core/HCLK, 51 MHz PCLK, and 25.5 MHz on both LCD and NOR. Compare with `d177-profile-wadcache`; both builds use the same WAD cache. The 25.5 MHz image compares DMA against 12.75 MHz polled NOR during boot, then logs clocks in hex Hz. Verify LCD image and buzzer audio on the physical unit; UART does not measure either.

Build `d177-profile-pcm` for the physical demo. It keeps the 25.5 MHz clocks and WAD cache, and mixes original digital (`DS*`) effects with up to 12 melodic MUS voices. Let a built-in demo run and listen for effects over the music. The first complete effect that overlaps a music note emits `PCM mixed samples` on UART0. To revert to PC-speaker effects, flash `d177-profile-clock255`.

`d177-profile-keytrace` runs a labelled keypad sweep before Doom starts. Keep all keys released at `KEYPROBE ready`. For each UART prompt, hold the named key briefly and release it before the next prompt; `C`, `E`, and `X` mean Cancel, Enter, and Clear. The scan window is 10 seconds per key. Use `d177-profile-pcm` for normal startup.

On the physical D177, changing only LCD SPI from 2.625 MHz to 10.5 MHz reduced the E1M5 demo's median LCD update from 187.3 ms to 56.8 ms and raised median frame rate from 2.16 to 2.58 FPS. In the faster run, the late-window median was higher for both non-LCD work per frame and WAD traffic than the early-window median; the LCD timing stayed flat. `other_ms` does not isolate flash wait from rendering.

### D177 bring-up image

Build with `pio run -e bringup` and direct-boot `.pio/build/bringup/firmware.bin` at the same internal-flash offset. For this diagnostic only, load the unmodified [`doom1.whx` from rp2040-doom `29a453c`](https://github.com/kilograham/rp2040-doom/blob/29a453c980918a03e40fc8b69b024e7a3bdb5dc2/doom1.whx) as external flash at offset zero.

The guest reads the WHX directory using standard SPI NOR `0x03`, sends an RGB565 test frame, then reads `DEMO1` to check that flash still works after LCD traffic. UART0 at 115200 8N1 logs the JEDEC ID without requiring a particular part. For that archive, expect `IWHX directory length=00001880 fnv1a=88fcc3e5` and `DEMO1 offset=000042f8 length=0000140e fnv1a=919c2242`. This image does not run the game or program external flash.

Both devices use SPIM3: NOR CS is PA5, LCD CS is PG14 (active low). Use the same bus in the emulator and on hardware; do not use a CPU alias as a substitute for serial reads.

## Hardware references

| Source | What to use |
| --- | --- |
| D177 course firmware | Working D177 course firmware. See `src/display.cpp`, `src/keypad.cpp` and `src/hal/hal_pins.hpp` for board behavior. Its `flash_fs.h` defines an 8 MiB course layout, not a SimpleDoom requirement. |
| MegaHunt chip research notes | Compiled chip research. Start with `mh1903/header_analysis.md`; use `mh1903/MH1903.svd` to locate registers and check its source notes before relying on a field. |
| MegaHunt peripheral reference | `MH1903 - English.pdf` describes the closely related MH1903S. Use it as a peripheral reference, but do not import its memory limits: the reference variant has 4 MiB internal flash and 640 KiB RAM. Check the package before using a pinout. |

Prefer measurements on the target D177, then the project's reverse-engineering notes in `mhdata`, over vendor datasheet claims. The maintainer reports that a MegaHunt technician said some published default values were deliberately incorrect. If initialization depends on a reset value, verify it on the D177 before the SDK changes it; an emulator reset value is not independent hardware evidence.
