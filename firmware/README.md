# Firmware

Arduino sketch for the breadboard prototype. Open `ESP32_Tetris_AudioVideo_Fixed/ESP32_Tetris_AudioVideo_Fixed.ino`.

## Build settings

| Setting | Value |
|---|---|
| Board | ESP32S3 Dev Module |
| ESP32 Arduino core | 3.3.11 |
| Flash size | 16 MB |
| PSRAM | OPI PSRAM |
| USB mode | Hardware CDC and JTAG |
| USB CDC On Boot | Enabled |
| Libraries | Adafruit GFX, Adafruit ST7735 and ST7789 |

Copy your own game file to a FAT32 microSD card as `/tetris.gb`. No game file is supplied.

## Pin map

| Function | GPIO | Function | GPIO |
|---|---|---|---|
| SPI clock (screen and card) | 12 | Up | 1 |
| SPI MOSI (screen and card) | 11 | Down | 2 |
| SPI MISO (card) | 13 | Left | 15 |
| Screen CS | 10 | Right | 16 |
| Screen DC | 9 | A | 17 |
| Screen reset | 14 | B | 18 |
| microSD CS | 8 | Start | 4 |
| I2S BCLK | 5 | Select | 21 |
| I2S LRC | 6 | | |
| I2S data out | 7 | | |

Buttons connect the pin to ground and use the ESP32's internal pull-ups, so a pressed button reads low. The custom board keeps the same pins.

## Main settings

| Setting | Value |
|---|---|
| Screen SPI clock | 40 MHz |
| microSD SPI clock | 10 MHz |
| Audio sample rate | 32 kHz, 16-bit |
| Audio queue | 8 blocks, with 4 filled before playback starts |
| Frame period | 16,742 µs |

## Diagnostics

Open the Serial Monitor at 115200 baud and send `d` to print one report. Useful fields:

| Field | Meaning |
|---|---|
| `frames` | Frames emulated since the last report |
| `late` | Frames that took longer than 16,742 µs |
| `rows` | Average/largest number of rows sent, then average/longest update time in µs |
| `q` | Blocks waiting now/most seen |
| `empty` | Times the audio task found the queue empty |
| `i2s0` | Times the I2S driver accepted no data |

`drops=0` at the end is fixed text, not a measurement. Dropping isn't possible in this version, because the emulator waits when the queue is full.

## Current limits

- Loads one game, `/tetris.gb`. There is no game menu.
- Cartridge saves are kept in memory only and are lost at power-off.
- Portrait layout at the original 160 x 144 size, with no scaling.
- The landscape rotation, battery reading and charge status needed by the custom board aren't written yet.
