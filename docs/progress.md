# Doom on a PAX D177: development log

## Current state

Doom boots on the physical PAX D177. The LCD starts black rather than showing uninitialized pixels. Internal flash holds the bare-metal firmware; external NOR holds an unmodified shareware IWAD. The bench unit is running polyphonic music and PCM effects on the onboard buzzer, with a 102 MHz core, both SPI devices at 25.5 MHz, and the 16 KiB WAD cache. The physical keypad mapping is still incomplete. The regular game build uses a 10.5 MHz LCD, polled NOR reads, and PC-speaker effects.

## 2026-12-01 — Port and emulator bring-up

- Target: PAX D177 with an MH1903, 1 MiB internal flash, and 1 MiB SRAM. The external flash is a 3.3 V XMC25Q64, identified by the maintainer as 64 Mbit (8 MiB). The closely related MH1903S documentation is useful for comparison, not as proof of this board's memory limits or reset values.
- Used [DoomGeneric `e257a09`](https://github.com/ozkl/doomgeneric/tree/e257a09527062bfb986b6e5e0780839b6cbd5b71) rather than [rp2040-doom](https://github.com/kilograham/rp2040-doom). DoomGeneric can read a stock IWAD without a memory-mapped flash window. rp2040-doom's packed WHX was used only for the early flash/display diagnostic. The game uses the 4,196,020-byte Doom 1.9 shareware `DOOM1.WAD` at external offset zero. No game assets are bundled.
- Reused the [Crasharalho](https://github.com/racerxdl/d177-crasharalho) panel setup and checked the keypad against the board references. The ST7735 LCD and NOR share SPIM3, with separate active-low chip selects on PG14 and PA5. The 320×200 indexed renderer is sampled directly into 160×120 pixels on the 160×128 panel, with no second RGB565 framebuffer. Removed the memory-heavy melt transition and kept the status bar redraw.
- `mhemu` verified direct boot at internal offset `0x1000` (vector address `0x01001000`), the first E1M1 load, and simultaneous held movement and fire. SysTick was corrected to use the 84 MHz core clock. Emulator timing is not a hardware frame-rate measurement.

## 2026-12-04 — Physical programming and first boot

- The CH341SPI GUI successfully programmed the external flash after the chip was removed and wired directly to the programmer. The written image was the stock WAD plus `0xff` padding to 8 MiB. The GUI responsiveness and Wayland HiDPI work was submitted separately as [upstream PR #4](https://github.com/bigbigmdm/CH341a_spi_programmer/pull/4). The chip was soldered back onto the D177.
- Programmed internal flash with [air105-uploader](https://github.com/racerxdl/air105-uploader) over UART0 at 115200 8N1, using CPU address `0x01001000`. Both the M0S/CKLink-Lite and FT232R reached the bootloader, but early uploads stopped at the second firmware sector. The uploader could advance after a missing or rejected erase ACK. With the local fix to require a successful erase ACK before writing, the FT232R wrote all 74 padded sectors without retries and the D177 rebooted into Doom. The exact earlier erase replies were not captured.
- Kept the serial connection open after upload so Doom's startup logs arrived on the same UART without reopening the port. This also made it possible to distinguish two failures that looked similar on the panel.

## 2026-12-04 — Sound, startup, and the freeze

- Added original Doom PC-speaker (`DP*`) effects to PWM6 on PG3, with a 256-byte lump buffer. Added a single-note arrangement from the original MUS scores without percussion. Sound effects take priority while the music keeps time. The maintainer confirmed both effects and music on the physical buzzer. PCM is not implemented.
- Cleared the LCD before lighting the backlight. `mhemu` showed all 20,480 pixels black at first display-on; physical LCD startup was not separately measured.
- The first black-screen report was the power bank switching itself off. A separate freeze was a real Doom halt. UART0 traced a failed 32,792-byte request to `R_GenerateComposite`, even though 43,236 contiguous bytes were reclaimable. Increasing the zone to 640 KiB did not fix it. The allocator skipped a purgeable block just before its search start; the fix backs up across the entire reclaimable run before setting the search sentinel. A regression reproduced the old failure and passed after the patch. Restored the 576 KiB zone, flashed the fix, and captured three minutes on UART0 without another Doom error. That is not an extended stability guarantee.

## 2026-12-04 — Why gameplay was choppy

Hardware measurements use the `d177-profile` build and the built-in attract demo on E1M5, with no keypad input. CPU and PCLK were 84 MHz and 42 MHz throughout. NOR used single-bit SPI `0x03` reads at 10.5 MHz; the CPU waited for a reply after every byte. Only the LCD divider changed in the A/B run.

| E1M5, median of steady telemetry windows | 2.625 MHz LCD | 10.5 MHz LCD |
| --- | ---: | ---: |
| LCD time per frame | 187.3 ms | 56.8 ms |
| Gameplay frame rate | 2.16 FPS | 2.58 FPS |
| Windows | 55 | 58 |

The LCD became 3.3× faster, but gameplay improved only 19%. In a separate run with both SPI clocks at 10.5 MHz, a spare TIMM0 channel timed the NOR transactions directly. After excluding the transition into E1M5, the 41 steady windows had a median of 72.25% of frame time in NOR reads, 236.25 ms of NOR time per frame, and 710.41 kB/s while reading. Two representative windows were about 76% NOR. The LCD time stayed flat while texture-heavy scenes caused larger stalls; the captures do not show a sustained slowdown over time or prove why each extra read happened.

Evidence: [sanitized UART profile records](evidence/d177-profiles.csv). The `run` column distinguishes the two LCD clocks and the direct NOR timing run. Empty `wad_ms` and `wad_sim_ms` fields mean that run did not measure NOR time directly. `window`, `lcd_ms`, and `wad_ms` are elapsed milliseconds; `wad_sim_ms` is a subset of both `wad_ms` and `sim_ms`. The CSV omits uploader output, device identifiers, and boot logs. For timing fields and reproduction, see [the profiling instructions](../AGENTS.md#measuring-frame-pacing-on-hardware).

## 2026-12-04 — SPIM3 NOR DMA experiment

The experimental builds clock the command and address with SPIM3's EEPROM-read mode, then transfer the RX FIFO directly into Doom's destination buffer on DMA channel 0. Each block is at most 4,095 bytes and uses a fresh NOR command. The LCD remains on the original polled path at 10.5 MHz. The two NOR builds isolate DMA at 10.5 MHz and the divider change to 21 MHz; each compares the stock IWAD against polled reads before demo profiling. The regular game still uses polled reads.

`mhemu` returned the expected WHX directory digest (`88fcc3e5`) and `DEMO1` digest (`919c2242`) before and after LCD transfers at both NOR clocks. A separate WAD probe matched host-computed digests and preserved RAM guard bytes for 1-, 4,094-, 4,095-, 4,096-, and 8,193-byte reads at both clocks.

The first physical upload could not reach the bootloader. Reconnecting the programmer restored access. Both DMA builds then matched all 4,196,020 IWAD bytes against polled reads on the physical D177, including the extra block-boundary and unaligned reads. The external NOR contents were not changed.

The maintainer saw no LCD glitches while trying the 21 MHz NOR build on the bench unit. This confirms the shared bus worked with the LCD still at 10.5 MHz; it does not validate a faster LCD clock.

Physical E1M5 comparison: discard the entry window and include complete windows ending at or before 736 demo tics. The 21 MHz run's next window crossed that cutoff, so its table covers 705 tics. The LCD clock, CPU clock, WAD, and demo were unchanged. Values are medians except where noted.

| Hardware metric | Polled 10.5 MHz | DMA 10.5 MHz | DMA 21 MHz |
| --- | ---: | ---: | ---: |
| Demo tics covered | 736 | 736 | 705 |
| E1M5 frame rate | 3.06 FPS | 4.24 FPS | 6.11 FPS |
| NOR throughput during reads | 710 kB/s | 1,162 kB/s | 2,320 kB/s |
| NOR time per frame | 236.25 ms | 145.90 ms | 73.48 ms |
| LCD time per frame | 56.75 ms | 56.82 ms | 56.80 ms |
| Longest iteration within the comparison | 664 ms | 403 ms | 244 ms |

The full 21 MHz capture also had a later 1,012 ms, one-frame window that read 1,846,100 WAD bytes in 309 requests and spent 796 ms in NOR reads. The polled capture stops before that point in the demo. Faster SPI reduced the cost per byte but did not eliminate stalls when the renderer requested a large volume of data. The trace does not yet identify the lumps responsible.

Evidence: [138 sanitized DMA UART windows](evidence/d177-dma-profiles.csv) and the [`nor-timed` polled baseline](evidence/d177-profiles.csv).

The DMA driver needs no transfer buffer. The profiling firmware without the diagnostic buffer leaves 23,092 bytes between `.bss` and the linker-reserved stack, after reserving 64 KiB each for heap and stack. This is a link-time limit, not measured free space in Doom's 576 KiB zone. Doom already evicts cached lumps and texture composites under memory pressure. Measure repeated reads before allocating another cache.

## 2026-12-04 — 21 MHz LCD trial

`d177-profile-lcd21` changes only the LCD clock from 10.5 to 21 MHz relative to `d177-profile-dma21`. The NOR stays at 21 MHz DMA, and boot-time byte-for-byte IWAD verification passed on the physical D177. The maintainer reported the physical panel looked normal while the demo ran. This is a short test on one unit, not a new panel rating.

With NOR held at 21 MHz DMA, the physical LCD trial collected 73 E1M5 windows. Discard the entry window and compare complete windows up to 1,825 demo tics. The 10.5 MHz and 21 MHz runs cover 1,825 and 1,816 tics, respectively. Median LCD time fell from 56.80 to 39.25 ms per frame, and median frame rate rose from 5.48 to 6.28 FPS. Median NOR throughput stayed at 2.32 MB/s in both runs. The LCD clock change saves about 18 ms per frame but does not eliminate flash stalls.

Evidence: [77 sanitized LCD trial UART windows](evidence/d177-lcd21-profile.csv), compared with `d177-profile-dma21` in the [DMA capture](evidence/d177-dma-profiles.csv).

## 2026-12-04 — Tracking WAD stalls to Doom's cache

`d177-profile-wadtrace` leaves both devices at 21 MHz and counts activity inside the IWAD and Doom zone. For each sampled frame it records same-frame rereads, purges by block owner, and reads made while `R_GenerateComposite` builds a wall texture. UART output occurs after the sampled frame.

On the physical D177, the worst sampled frame took 1,206 ms, of which 977 ms was NOR time. Doom read 2,267,776 bytes in 368 reads from just 29 distinct lumps. Same-frame rereads accounted for 95.5% of the traffic. Two wall patches totaling 13,456 bytes, `WLA128_1` and `WALL03_7`, were read and purged 157 and 159 times respectively, accounting for 93.6% of all bytes read. The renderer built 163 wall composites and the allocator purged 163 composite blocks. Reads made during composite generation accounted for 35.4% of the bytes; caching only composites would leave substantial traffic elsewhere.

Evidence: [physical frame counters](evidence/d177-wadtrace-frames.csv) and [ranked WAD lumps](evidence/d177-wadtrace-lumps.csv). `repeat_bytes` excludes the first read of each lump in a sampled frame; purge bytes include allocator metadata. The two hot names are patch entries in the IWAD's `PNAMES` directory.

This is cache thrashing, not a slow flash transaction: the NOR still sustained about 2.32 MB/s in the sampled stall. The next experiment is a small zone-independent cache for repeatedly requested immutable WAD data, compared at the same demo position. It can reduce NOR traffic without changing allocation order. Composite rebuilds and drawing cost must be measured separately.

In an x86-64 hosted `DEMO1` replay with a synthetic clock and a 680 KiB zone, level tic 1,841 read 2,324,728 bytes, of which 95.7% were same-frame rereads. The same two wall patches were each purged and reloaded more than 160 times, and 168 wall composites were built and purged. The same counts appeared at 640–720 KiB in the hosted replay; this is not a hardware memory or speed measurement. Hosted trials that searched free blocks first or used the current free block before backing up both failed on fragmented allocations despite enough total reclaimable memory.

## 2026-12-04 — 16 KiB WAD read cache

`d177-profile-wadcache` retains exact immutable WAD read ranges in 7 KiB and 9 KiB slots outside Doom's zone. After a slot fills, a different range must be seen twice before it can replace that slot. Large reads bypass the cache. Doom's allocator, renderer, and 21 MHz SPI clocks are unchanged. The cache uses 16,656 bytes including metadata, leaving 2,332 bytes below the linker-reserved stack in this diagnostic build.

In the hosted `DEMO1` replay at level tic 1,841, backing reads fell from 376 to 52 and traffic fell from 2,324,728 to 162,560 bytes (93.0%). A host smoke test compared data with the stock IWAD through hits, admission, replacement, and bypass, and checked that a failed read does not populate the cache. The hosted replay measures read traffic, not physical SPI time or frame rate.

The first physical attempt timed out before erase. The retry uploaded successfully, passed the full raw IWAD comparison, and recorded 90 E1M5 windows (2,780 steady demo tics) without a Doom error.

At fixed 21 MHz clocks, compare complete E1M5 windows after the entry window through 1,876 elapsed demo tics. The cached run's final complete window ended at tic 1,867, nine tics earlier than the uncached run.

| Physical E1M5 metric | No cache | 16 KiB cache |
| --- | ---: | ---: |
| Median FPS | 5.73 | 6.57 |
| Worst frame | 1,354 ms | 575 ms |
| Late-scene median FPS (windows within tics 1,760–1,876) | 0.84 | 1.92 |
| Late-scene median NOR bytes per frame | 2,230,193 | 218,487 |
| Late-scene median NOR time per frame | 961 ms | 94 ms |

Late-scene complete windows cover tics 1,761–1,876 without the cache and 1,777–1,867 with it. The cache removed about 90% of per-frame NOR traffic in that interval, but the late scene still ran below 2 FPS. In the cached window that contains the longest frame, NOR consumed 154 ms across two frames, with 79 ms of LCD and 15 ms of simulation: the remaining time needs renderer instrumentation before assigning it to composite rebuilds.

Evidence: [94 sanitized UART profile windows](evidence/d177-wadcache-profile.csv), compared with the [uncached 21 MHz LCD profile](evidence/d177-lcd21-profile.csv).

## 2026-12-04 — Renderer timing and clock headroom

The current 168 MHz PLL runs the core and HCLK at 84 MHz. PCLK is HCLK divided by two, and SPIM3's minimum divider is two, giving 21 MHz serial clocks. MegaHunt's MH1903S datasheet V1.5 §3.2.4 (printed p. 13) and `FREQ_SEL[4]` (printed p. 16) specify undivided HCLK only at core clocks up to 102 MHz. The local SDK's `SYSCTRL_HCLKConfig()` selects HCLK /2 above that threshold. MegaHunt's MH1903 brief V1.5 also lists a 204 MHz core, 102 MHz HCLK, and 51 MHz PCLK operating point. That clock tree gives 25.5 MHz NOR SPI; 42 MHz SPI would need 168 MHz HCLK with the known minimum divisors, outside the documented configuration. This is not a measured silicon cutoff. A PLL change needs a separate hardware trial with UART, audio timing, and IWAD readback checks. Keep the LCD within its separately tested range.

The vendor `BAUDR.SCKDV` register description (§18.4.7, printed p. 159, in both the full OCR manual and MH1903S V1.5) gives `SCK = PCLK / SCKDV` and permits only even divisors from 2 to 65,534. The SDK also starts at `/2`.

On the physical D177, `d177-profile-baud1` wrote `BAUDR=1` directly while SPIM3 was disabled. Readback was `0`, and a read-only `0x9f` JEDEC transaction timed out without receiving any SPI data. The `/2` control read back `2` and returned JEDEC ID `20 40 17`. The firmware restored `/2` before the normal IWAD verification. `mhemu` reproduced the register and transfer behavior separately.

After restoration, the hardware passed verification of all 4,196,020 IWAD bytes and logged 20 title frames in its first 1,018 ms profiling window. The probe runs Doom at the same clocks as `d177-profile-wadcache`.

```text
BAUDR probe div2=00000002 jedec=00204017 div1=00000000 no_rx id=00000000
BAUDR restored=00000002
NOR DMA verified: 0x004006b4 bytes and edge cases
```

`d177-profile-render` keeps the 16 KiB WAD cache and both SPI clocks unchanged. It measures mutually exclusive renderer phases in the longest sampled frame per roughly 30 late E1M5 tics. The hosted replay exercised all seven samples and checked that the sum of phase times did not exceed the frame. Host times are not hardware measurements.

At hosted tic 1,846, the renderer rebuilt 201 composites. Rebuilds (including allocation and patch processing) took about 52% of that hosted frame, versus 19% for the rest of BSP traversal and opaque-wall drawing. The physical D177 did not answer the bootloader during the bounded upload retry, so no firmware was written and this attribution is not yet measured on the board.

## 2026-12-04 — 25.5 MHz LCD and NOR trial

`d177-profile-clock255` keeps the 16 KiB WAD cache and selects the 204 MHz PLL with a divide-by-two core clock. UART reported 102 MHz core/HCLK and 51 MHz PCLK on the physical D177. Both devices use the `/2` divider, giving 25.5 MHz for LCD and NOR. The firmware matched all 4,196,020 IWAD bytes and the edge-case reads against 12.75 MHz polled NOR. This verifies NOR data, not LCD pixels or buzzer audio.

The maintainer reported that the LCD still looked normal at 25.5 MHz. This is a short observation on one unit; sound quality and extended play were not checked in this trial.

Hardware A/B with the same WAD cache: discard the E1M5 entry window and take complete windows ending by elapsed demo tic 1,876. The actual endpoints were 1,867 and 1,870. The clock tree changed together, so this is not a measurement of SPI speed alone.

| Physical E1M5 metric | 84 MHz core, 21 MHz SPI | 102 MHz core, 25.5 MHz SPI |
| --- | ---: | ---: |
| Median FPS | 6.57 | 7.98 |
| Median LCD time per frame | 39.25 ms | 32.30 ms |
| Median NOR throughput during reads | 2.32 MB/s | 2.81 MB/s |
| Worst frame | 575 ms | 504 ms |
| Late-scene median FPS (windows within tics 1,760–1,876) | 1.92 | 2.28 |

Evidence: [67 sanitized UART windows](evidence/d177-clock255-profile.csv) with 63 E1M5 windows and 2,077 steady E1M5 tics captured. The [21 MHz cached trace](evidence/d177-wadcache-profile.csv) is the control. No Doom error was reported during this capture.

## 2026-12-04 — PCM effects on the buzzer

`d177-profile-pcm` keeps the 102 MHz core, 25.5 MHz SPI, and 16 KiB WAD cache. It replaces the PC-speaker effects with original unsigned 8-bit `DS*` samples, trimming the same 16 samples from each end as DoomGeneric's existing DMX backend. The 55 PCM lumps in the shareware IWAD use 11,025 or 22,050 Hz. The foreground loads the full effect into one 20 KiB newlib heap buffer; the longest trimmed effect is 18,560 bytes. No WAD or SPI read occurs in an audio interrupt.

The initial trial switched PWM6/PG3 between a 64 kHz PCM carrier and direct tone output for the music. Effects used one voice and took over the buzzer until playback ended. The non-PCM `d177-profile-clock255` image remained the demo fallback.

On the physical unit, the full IWAD readback passed. During gameplay UART logged `PCM completed samples=0x000016d3`, which matches the trimmed 5,843 samples of `DSWPNUP` at 11,025 Hz. The capture continued through eight gameplay windows without a Doom error, and the maintainer confirmed PCM was audible on the buzzer. Music recovery and playback CPU cost were not separately measured.

The maintainer heard glitches when the PCM effects interrupted music. The first software mixer used one 22,050 Hz interrupt and one PWM carrier for both streams instead of switching timer modes. It resampled each effect with a fixed-point source pointer and synthesized one MUS pitch as a square wave. The carrier stays active across overlapping sounds and stops after 100 ms of silence. The host smoke check exercised the full unsigned 8-bit sample range and both native shareware sample rates.

A host test ran the actual mixer interrupt against simulated timer registers: two 11,025 Hz source samples produced four output samples over the ongoing music, and both the music and PWM configuration continued unchanged after the effect.

On the D177, that build passed full IWAD verification and reported `PCM mixed samples=0x000016d3`: an effect of 5,843 source samples completed with music present in the mix. UART logged ten gameplay windows without a Doom error. The maintainer confirmed that the sound worked but noticed missing notes. This version played only the highest active melodic note, folded pitches into the buzzer range, and omitted percussion. Mixer CPU cost was not measured.

### Polyphonic music

The first polyphonic PCM build played up to 12 melodic voices, including chords within one MUS channel. It used triangle waves with gain divided across the active voices. It added note velocity, channel volume, and pitch bend, but did not emulate percussion or MIDI instruments.

The host smoke check rendered all 13 shareware tracks with the firmware's MUS player. Peak polyphony was 11 voices in `D_INTRO` and 5 in `D_E1M1`. The check verified that releasing a note leaves the other note in the same channel sounding, and that the mix stayed within PWM bounds. The PCM and PC-speaker fallback profiles both built.

The 304,356-byte image booted on the physical D177 and verified the whole IWAD. UART reported seven simultaneous voices on the title screen and a 5,843-sample effect mixed with music during the built-in E1M5 demo, but the maintainer could hear only effects. Nonzero samples and voice counts do not prove that the buzzer produces audible music.

The revised mix restores square waves and the pitch range of the audible monophonic build. The highest part keeps the old melody gain; accompaniment shares a separate budget of up to half that gain. The mixer limits music peaks without turning down effects.

At the default music setting, a host check measured the original square-wave amplitude on a solo note and verified both pitches in a chord. All 13 shareware tracks stayed in PWM range at maximum music and effect volume.

The 304,452-byte square-wave build verified the full IWAD on the D177, reported seven title-screen voices, and reached E1M1. The 25-window capture did not log a completed overlapping effect. The maintainer confirmed that the music was audible again and sounded better, though it still sounded a bit off. The synth folds pitches into the buzzer range and omits percussion and original instrument sounds.

The louder PCM mix doubles music amplitude (+6 dB before limiting). Effects keep the same gain; peaks above the combined PWM budget are limited. The host check measured the solo melody at 32 instead of 16 at the default setting, verified unchanged effect-only output, and checked the PWM bounds across all supported input samples and effect volumes.

On the D177, the louder 304,468-byte image verified the full IWAD and reported seven title-screen voices and a completed 5,843-sample effect over music. The maintainer confirmed that the music sounded louder and that the mix sounded good for the demo. Effect gain was left unchanged to preserve headroom.

## 2026-12-04 — Physical keypad discrepancy

The physical unit treated `7` as Enter and `9` as turn-right under the emulator-derived map. The first UART trace reported the raw bit patterns before Doom's bindings. A second scan drove PH0–PH7 low one at a time and sampled pulled-up PF4–PF12. The labelled presses for `7`, `9`, and `0` gave PH3/PF10, PH1/PF10, and PH2/PF12, respectively. No contact was detected for the other labelled presses in that scan range. These are observations on this unit, not a complete physical matrix. The keypad contacts are on the MCU board, with no flex cable. No gameplay mapping was changed; keypad work was deferred for the demo.

Evidence: [labelled contact sweep](evidence/d177-keypad-contacts.csv). Blank cells mean no contact detected in the scan, not that the key is unconnected.

## Next experiments

1. Profile CPU time spent rebuilding composites and drawing walls in the late E1M5 scene with the WAD cache active.
2. Test the 21 MHz DMA build in longer play sessions before replacing the regular polled build.
3. Check music recovery and measure PCM playback CPU cost before making it the default.

Append later experiments with the setup, result, and verification limits. Keep emulator and physical results separate and publish only sanitized evidence.
