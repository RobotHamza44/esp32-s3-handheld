# ESP32-S3 handheld game console

A Game Boy-style handheld built around an ESP32-S3. The breadboard prototype runs Tetris from a microSD card at about 59.7 frames per second, with sound. A custom motherboard is now being designed in Altium.

I've loved gaming since I was young. As a kid I spent hours jailbreaking my iPad or my dad's phone to run emulators, and I still play Tetris on my phone. I wondered how cool it would be to play it on a handheld I built myself.

![Breadboard prototype running Tetris](docs/images/prototype.jpg)

*Frame from a video of the prototype running Tetris.*

## Status

| Part | Status |
|---|---|
| Breadboard prototype | Working: picture, sound, buttons and microSD loading |
| Motherboard schematic (Landscape R03) | Passed Altium's electrical rules check with 0 errors and 6 expected warnings |
| PCB layout | Parts placed, **routing in progress**. Design rule check not run |
| Custom board hardware | Not built. Nothing on it has been tested |
| Enclosure | Not started |

## Results from the prototype

- 13,226 frames (about 3 minutes 40 seconds) without the audio queue running empty once
- Average screen update of 2.4 ms, sending only the rows that changed
- Worst full-screen update of 10.9 ms, inside the 16.7 ms available per frame

The story behind these numbers, including an audio crackle that took several attempts to fix, is in the [design report](docs/design-report.md).

## How it works

```
microSD card --SPI--> ESP32-S3 --SPI--> 240 x 320 screen
                        |   ^
                       I2S  +--- 8 buttons
                        v
                  MAX98357A amp --> speaker
```

1. At startup the game file is copied from the microSD card into the ESP32's PSRAM, so the card isn't read during play.
2. CPU core 1 runs the emulator and updates the screen.
3. CPU core 0 runs a separate task that feeds sound to the amplifier.

## The custom board

![Schematic of the motherboard, Landscape R03](docs/images/schematic-r03.png)

The board replaces the breadboard modules with one 128 x 68 mm motherboard: USB-C, a battery charger, a 3.3 V buck-boost regulator, the ESP32-S3 module, an audio amplifier, a microSD socket and a backlight driver. A separate hardware circuit blocks charging when the battery gets too warm, without relying on software.

A sharper version is in the [schematic PDF](hardware/Landscape-R03-schematic.pdf), and there are [close-ups of each section](hardware/README.md#schematic-section-by-section).

## What's in this repository

| Folder | Contents |
|---|---|
| [`docs/`](docs/design-report.md) | Design report: decisions, troubleshooting and what's left |
| [`firmware/`](firmware/README.md) | Arduino sketch, pin map and build settings |
| [`hardware/`](hardware/README.md) | Altium project, schematic PDF, parts list, connections and bench checklist |

No game files are included. You need your own legally obtained `.gb` file.

## Next steps

1. Test-fit the real screen and confirm its connector
2. Add backlight dimming to the schematic
3. Finish routing the board and run Altium's design rule check
4. Order it, then work through the [bench checklist](hardware/README.md#bench-checklist) before connecting a battery

## Built with

- [Peanut-GB](https://github.com/deltabeard/Peanut-GB) by Mahyar Koshkouei, for Game Boy emulation (MIT). A small change here timestamps sound writes.
- Gb_Snd_Emu 0.1.4 by Shay Green (Blargg), for Game Boy sound (LGPL 2.1 or later), unmodified.

This project adapts them to an ESP32-S3 with an SPI screen, I2S audio, microSD loading and physical buttons. Licences and details are in [THIRD_PARTY.md](THIRD_PARTY.md).

## Licence

My own work here is under the [MIT licence](LICENSE). Third-party parts keep their own licences.
