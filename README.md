# SimpleDoom

Doom runs as bare-metal firmware on the PAX D177 payment terminal. SimpleDoom ports [DoomGeneric](https://github.com/ozkl/doomgeneric) to the MegaHunt MH1903 (1 MiB RAM, 1 MiB internal flash). The game reads its WAD from external SPI flash and uses the terminal’s LCD and buzzer.

<img src="d177-doom.jpg" alt="Doom’s title screen on a physical PAX D177" width="400">

## Build and run

Install PlatformIO Core and GNU `patch`. From the SimpleDoom checkout, build the firmware:

```sh
pio run -e d177
```

From a separate `mhemu` checkout, run `go run ./cmd -machine d177` without `-boot-rom`. In **Session setup**, load SimpleDoom’s `.pio/build/d177/firmware.bin` at internal-flash offset `0x1000`. Select the raw Doom 1.9 shareware `DOOM1.WAD` as **Flash data**, then select **Apply** and **Start**. The WAD is not included; see the [IWAD extraction instructions](AGENTS.md#running-doom-in-mhemu).

For the physical demo, build `d177-profile-pcm` for digital sound effects and polyphonic music. The physical keypad mapping is incomplete; let the built-in demo start without input. See the [hardware programming notes](docs/progress.md#2026-12-04--physical-programming-and-first-boot) and the [development log](docs/progress.md) for measured results and open issues.

## License

SimpleDoom is licensed under [GPL-3.0-or-later](LICENSE). DoomGeneric and the Chocolate Doom pitch table retain their upstream GPL-2.0-or-later notices. The MegaHunt SDK and the display setup adapted from [D177 Crasharalho](https://github.com/racerxdl/d177-crasharalho) retain their [Apache 2.0 terms](LICENSES/Apache-2.0.txt). GPLv3 is compatible with Apache 2.0; GPLv2 is not. The software license does not cover Doom game data or artwork.
