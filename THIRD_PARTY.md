# Third-party work

## Included in this repository

### Peanut-GB

- File: `firmware/ESP32_Tetris_AudioVideo_Fixed/peanut_gb.h`
- Author: Mahyar Koshkouei. Parts come from [SameBoy](https://github.com/LIJI32/SameBoy) by Lior Halphon.
- Source: <https://github.com/deltabeard/Peanut-GB>
- Licence: MIT. The full text is at the top of the file.
- **Modified.** An `audio_cycles` counter was added. It advances after each emulated instruction, so each sound register write can be timestamped.
- Compared with Peanut-GB's main branch on 29 December 2026, the only other difference is one line that handles writes to the joypad register.

### Gb_Snd_Emu 0.1.4

- Files: `firmware/ESP32_Tetris_AudioVideo_Fixed/src/gb_apu/`
- Author: Shay Green (Blargg), 2003 to 2005
- Licence: GNU LGPL 2.1 or later. The full text is in [`Gb_Snd_Emu_LGPL.txt`](firmware/ESP32_Tetris_AudioVideo_Fixed/Gb_Snd_Emu_LGPL.txt).
- **Not modified.** All 14 files match the 0.1.4 release.

### KiCad footprint library

- The pad patterns for U6 (USB protection) and J4 (microSD socket) follow footprints from the [KiCad libraries](https://www.kicad.org/libraries/license/), checked against the manufacturers' published sizes.
- Licence: CC BY-SA 4.0 with KiCad's design exception.

## Needed to build, but not included

- [Arduino core for the ESP32](https://github.com/espressif/arduino-esp32)
- [Adafruit GFX](https://github.com/adafruit/Adafruit-GFX-Library)
- [Adafruit ST7735 and ST7789](https://github.com/adafruit/Adafruit-ST7735-Library)

## Trademarks

Game Boy is a trademark of Nintendo and Tetris is a trademark of Tetris Holding. This is a student project with no connection to either.
