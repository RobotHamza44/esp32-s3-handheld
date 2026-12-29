# Hardware: motherboard, Landscape R03

> **Do not manufacture this board yet.** The parts are placed and routing is in progress. The board file here shows the placement, before any copper traces. No hardware has been built or tested.

![Placement of the front and rear parts](../docs/images/placement-r03.png)

## Files

| File | Contents |
|---|---|
| `Landscape-R03.PrjPcb` | Altium project. Open this one first |
| `Landscape-R03.SchDoc`, `.PcbDoc`, `.PcbLib` | Schematic, board and footprints |
| `Landscape-R03-schematic.pdf` | Schematic, for reading without Altium |
| `BOM.csv` | Parts list with manufacturer part numbers |
| `Connections.csv` | Every pin and the net it connects to |
| `Placement.csv` | Part positions in mm from the top-left, seen from the front for both sides. Not a pick-and-place file |
| `Mechanical.dxf` | Board outline and space reserved for the screen, battery and speaker |

The board has 88 components and 62 nets.

## Main parts

| Ref | Part | Job |
|---|---|---|
| U1 | ESP32-S3-WROOM-1-N16R8 | Processor, 16 MB flash and 8 MB PSRAM |
| U2 | BQ25185 | Battery charger and power path |
| U3 | TPS63802 | 3.3 V buck-boost regulator |
| U4 | MAX98357A | I2S audio amplifier |
| U5 | LM27951 | Backlight driver |
| U6 | TPD2EUSB30A | USB static protection |
| U7 | TLV3011B | Hardware charging temperature cutoff |

## Schematic, section by section

Taken from Altium.

### USB-C input and battery charger

![USB-C input and battery charger](../docs/images/schematic/1-usb-c-and-charger.png)

### Charge temperature cutoff and 3.3 V regulator

![Charge temperature cutoff and 3.3 V regulator](../docs/images/schematic/2-temperature-cutoff-and-regulator.png)

### ESP32-S3 processor

![ESP32-S3 processor](../docs/images/schematic/3-esp32.png)

### Controls and audio

![Controls and audio](../docs/images/schematic/4-controls-and-audio.png)

### Screen connector and backlight

![Screen connector and backlight](../docs/images/schematic/5-screen-and-backlight.png)

### microSD card and overview

![microSD card and overview](../docs/images/schematic/6-microsd-and-overview.png)

## Electrical rules check

![Altium messages panel: 6 warnings and no errors](../docs/images/erc-r03.png)

Run on 29 December 2026: 0 errors and 6 "no driving source" warnings. Each of those nets is set by a resistor, a divider or a switch instead of a chip output, so the warnings are expected:

| Net | Set by |
|---|---|
| `AMP_GAIN` | R29 to 3.3 V |
| `EN` | Pull-up R1, reset button SW10 |
| `FB` | Divider R11 and R12 |
| `HOT_REF` | Resistors R22, R23 and R24 |
| `REG_EN` | Power switch SW11, pull-down R10 |
| `TS_F` | Filter R21 and C21 from the battery sensor |

The design rule check (DRC) comes after routing.

## Open before finishing the routing or ordering

- **J3, screen connector:** on hold until a real screen confirms which side its contacts face. Molex 54104-4031 is the candidate.
- **Screen version:** Rev 2B only. Pin 33 is driven high here, and it is ground on Rev 2A.
- **Backlight dimming:** the driver's PWM pin is tied to 3.3 V. The plan is to move it to a spare ESP32 pin.
- **J4, microSD socket:** add keepouts for the five marked areas underneath, and compare once with Hirose's 2D drawing.
- **Stock:** check part availability again before ordering.

## Bench checklist

For the first assembled board, in this order. Stop at the first result that doesn't match. Test points: TP7 USB 5 V, TP8 SYS, TP9 TS, TP10 CE_N, TP11 battery +, TP12 ground.

| # | Do this | Expect |
|---|---|---|
| 1 | No power. Check VBUS, SYS, BAT+ and 3.3 V to ground. Leave J2 empty, power switch off, 10k resistor across J6 | No shorts |
| 2 | Feed 5 V into USB from a supply limited to 100 mA | SYS 4.4 to 4.6 V, TS 0.365 to 0.395 V, CE_N under 0.3 V |
| 3 | Swap the 10k for 4.7k, like 46 °C | CE_N rises to SYS, TS reads 0.17 to 0.19 V |
| 4 | Swap it for 8.2k, like 30 °C | CE_N under 0.3 V |
| 5 | Refit 10k. Put a 3.7 V supply on J2 with a 6.8 Ω 5 W resistor across it as a stand-in battery. Raise the USB limit to 600 mA | 285 to 315 mA into J2 with the console off. USB never over 500 mA with it on |
| 6 | Swap in 4.7k while charging | Charge current drops to zero |
| 7 | Swap in 33k, like −4 °C, console on | Zero current, STAT1 low, STAT2 high |
| 8 | Leave J6 open | Zero current |
| 9 | Short J6 for a few seconds, no longer than 10 | Zero current |
| 10 | Unplug USB. Vary the stand-in battery from 3.0 to 4.2 V | IO3 reads half, within 3% |
| 11 | USB unplugged, switch off, 3.7 V on J2, 6.8 Ω resistor removed | About 20 µA. Investigate anything over 100 µA |
| 12 | Fit the real sensor. Tape it and a thermometer to a metal plate and warm it slowly | CE_N rises before 45 °C |
| 13 | Meter the battery plug before it touches J2 | Pin 1 negative, pin 2 positive |
| 14 | First charge, on a surface that can't burn, with a thermometer on the cell. Stay with it | Stops at 4.2 V, cell stays under 45 °C |
