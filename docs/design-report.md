# Design report: ESP32-S3 handheld game console

This report covers the choices behind the console, the problems found along the way and what is still unproven.

**In short:** the breadboard prototype plays Tetris with sound at about 59.7 frames per second. The custom motherboard has a finished schematic that passes Altium's electrical rules check, and the board is now being routed. It hasn't been built. Every battery and charging figure below is a calculation, not a measurement.

## 1. Why I built this

I've loved gaming since I was young, especially old Nintendo consoles. As a kid I remember spending hours and hours jailbreaking my iPad or my dad's phone to run emulators and play old DS, NES and Game Boy games. I also love Tetris and still play it on my phone. I wondered how cool it would be to play it on a handheld I built myself.

## 2. Goal and approach

The goal is a handheld that plays original Game Boy games on its own battery, on a custom circuit board.

The work was split into two stages:

1. **Breadboard first.** Ready-made modules proved that the processor, screen, sound, storage and buttons worked together. The first parts order came to C$27.49.
2. **Custom board second.** This stage is in progress. It replaces the modules with individual chips, and adds what the breadboard doesn't have: battery, charging, power switch and USB-C.

The board keeps the same ESP32 pins as the breadboard, so the tested code should mostly carry over.

## 3. Prototype decisions

| Decision | Why |
|---|---|
| ESP32-S3 with 8 MB PSRAM (N16R8) | I wanted to be sure it could run Game Boy games. It has room to hold a whole game in memory, plus two cores to separate emulation from sound |
| Copy the game to PSRAM at startup | The microSD card and screen share SPI wires. Not reading the card during play leaves them free for the screen |
| I2S amplifier (MAX98357A) | I expected audio problems even with I2S, so I wanted the cleaner option from the start. Sound stays digital up to the amplifier, instead of using filtered PWM |
| Existing emulator cores | [Peanut-GB](https://github.com/deltabeard/Peanut-GB) and Blargg's Gb_Snd_Emu handle the Game Boy itself, so the work could focus on the hardware around them |
| Buttons connect to ground | The ESP32's internal pull-ups hold each pin high, so the buttons need no extra resistors |

## 4. Prototype troubleshooting

### Audio crackle

This was the hardest problem. Sound played, but with crackling.

**Narrowing it down.** Sound was tested in stages:

1. A clean tone generated in code
2. An MP3 stored in the program
3. An MP3 read from the microSD card, which showed that processing the audio was taking too long
4. The full emulator, with picture and sound
5. The emulator again with the screen turned off

![Early sound test with only the ESP32, amplifier and speaker](images/speaker-test.jpg)

*An early sound test with only the ESP32, amplifier and speaker connected.*

With the screen off, the sound was clean by ear. The saved test notes also record a run of more than 40 seconds that missed no frame deadlines. So the emulator and amplifier could keep up on their own, and driving the screen was a big part of the problem.

The test itself had a problem too. The first screen-off version printed a report over USB every 5 seconds, and the sound paused at the same rate. Turning those reports off and filling half the queue before playback were the changes made next. The final version prints a report only when asked.

**Cause 1: sound was being thrown away.** The emulator hands sound to the amplifier through a queue. In early versions, a full queue deleted its oldest block to avoid slowing the picture. Each deletion left a gap in the waveform.

*Fix:* a queue of 8 blocks that never deletes. When it's full, the emulator waits. Playback starts only after 4 blocks are ready, which gives about 67 ms of reserve.

**Cause 2: the screen took too long.** A full Game Boy picture is 160 x 144 pixels, or 46,080 bytes. At 40 MHz, that takes at least 9.2 ms of a 16.7 ms frame. Cutting the picture to about 25 full updates per second still left some crackle, because the sustained screen traffic could drain the sound reserve.

*Fix:* compare each picture with the one already on screen and send only the rows that changed. In Tetris, that's 24 of 144 rows on average.

**Two supporting changes:**

- Sound output runs in its own task on core 0, away from the emulator on core 1.
- Each frame aims for a fixed point in time instead of adding a delay after the last one. One slow frame no longer delays all the ones after it.

**Result:** by the end, the crackle was completely gone by ear. The final test run recorded:

| Measurement | Value |
|---|---|
| Frames in the test run | 13,226, about 3 minutes 40 seconds |
| Times the audio queue ran empty | 0 |
| Average rows sent per screen update | 24 of 144 |
| Average screen update | 2.4 ms |
| Longest update (full screen) | 10.9 ms |

One limit of this test: the counters watch the software queue. The Arduino I2S library doesn't report whether the hardware buffer behind it ever ran out.

### Sound accuracy

The first sound emulator (MiniGB) was replaced with Gb_Snd_Emu, which is more accurate. It needs to know when each sound register changes, so a cycle counter was added to Peanut-GB to timestamp every write.

### Wiring problems

| Symptom | Cause | Fix |
|---|---|---|
| Buttons did nothing | Half of the breadboard's ground rail wasn't connected to the other half, so the buttons had no path to ground | Connect both halves |
| Confusion over how to wire the screen | Both the module and its store page said I2C, but it actually uses SPI | Wire and drive it as SPI |
| Not enough room for wires | The ESP32 board was too wide for one breadboard | Use a second breadboard to reach the pins on both sides |

## 5. Motherboard decisions

### Power

**Buck-boost regulator (TPS63802).** A lithium battery falls from 4.2 V when full to around 3 V when empty, and the console needs 3.3 V. A buck converter only steps down and a boost only steps up. A buck-boost does both, so nearly the whole battery is usable.

**Charger with power path (BQ25185).** With USB connected, the console runs from USB and spare current charges the battery. The charger sits before the regulator, so the battery can charge with the console off.

**The switch controls a signal, not the full current.** It turns the regulator on through its enable pin, so a small slide switch is enough.

### Battery temperature protection

The charger has a built-in hot limit of about 60 °C, but this battery's datasheet says not to charge above 45 °C. The two didn't match, so a separate circuit was added.

A comparator with its own voltage reference (TLV3011B) watches a sensor taped to the battery and allows charging only while it's cool.

| Threshold | Nominal | Worst case with part tolerances |
|---|---|---|
| Stop charging | 40 °C | 36 to 44 °C |
| Start again | 38 °C | 34 to 42 °C |
| Charger's own backup stop | 60 °C | 55 to 65 °C |
| Charger's cold stop | 1 °C | −1.5 to 3.5 °C |

- **Why 40 °C:** the worst case stays under 45 °C. The cost is that a warm console may stop charging early.
- **Why a gap between stop and restart:** without it, charging could flicker on and off at the limit.
- **Why not use software:** code can crash. The ESP32 can read the charging status but can't turn charging on.
- **What happens on failure:** if the comparator loses power, a pull-up resistor holds charging off.

It doesn't cover everything. If the comparator's output stuck low, only the 60 °C backup would remain. If the sensor came off the battery, nothing would detect it. The cold stop can also reach slightly below the battery's 0 °C limit, so a very cold console shouldn't be charged.

### Component values

| Part | Value | What it sets | Why |
|---|---|---|---|
| R8 | 1 kΩ | 300 mA charging | Gentle for an 1100 mAh battery. A full charge takes about 4 to 5 hours |
| R7 | 18 kΩ | 4.2 V charge, 500 mA USB limit | 4.2 V is full for this battery. 500 mA is the most a standard USB 2.0 port provides |
| R11, R12 | 511 kΩ, 91 kΩ | 3.3 V output | 0.5 V × (1 + 511/91) = 3.31 V |
| R22, R23, R24 | 100 kΩ, 22 kΩ, 4.7 MΩ | 40 °C stop, 38 °C restart | Divides the 1.242 V reference to about 0.22 V, the sensor's voltage at 40 °C |
| R25, R26 | 470 kΩ each | Battery voltage reading | Halves 4.2 V to a level the ESP32 can read, and draws less than 5 µA |
| R13 | 12.4 kΩ | About 20 mA per backlight string | 12.5 kΩ was the ideal value but isn't a standard one |
| R29 | 0 Ω | 6 dB amplifier gain | The amplifier runs from 3.3 V here instead of 5 V, so higher gain would distort sooner |
| C2 | 22 µF | ESP32 supply storage | Matches Espressif's own schematic for the module |

### Layout

- Buttons, screen and power switch are on the front. Most other parts are on the rear.
- The ESP32's antenna hangs over a notch in the board, to keep copper away from it.
- The fine-pitch chips are all on the rear, so only one side needs factory assembly. The rest can be soldered by hand.

## 6. Problems caught before ordering

Finding these on paper is much cheaper than finding them on a finished board.

| Found | Why it mattered | What changed |
|---|---|---|
| Three footprints (amplifier, USB protection, microSD socket) didn't match the manufacturers' sizes | The parts might not have soldered properly | Corrected in R03 |
| Every schematic pin had the type "passive" | Altium's rules check can't catch most mistakes without real pin types | Set from the datasheets before running the check |
| The amplifier's gain pin was unconnected, which means 9 dB | More likely to distort on 3.3 V | Set to 6 dB with R29 |
| No way to measure the battery | The console couldn't show a battery level | Added a voltage divider and charge status signals |
| The chosen screen connector has contacts on the bottom, but the folded cable appears to need them on top | The screen might not have connected at all | On hold until a real screen is test-fitted |

### Revisions

| Version | Main change |
|---|---|
| R01 | First landscape schematic and part placement. Charging disabled on purpose |
| R02 | Added temperature protection, battery reading, charge status, real pin types and full part numbers. The schematic was later redrawn in labelled sections |
| R03 | Same circuit as R02, with three footprints corrected and four parts moved slightly |

R03 passed Altium's electrical rules check on 29 December 2026 with 0 errors and [6 expected warnings](../hardware/README.md#electrical-rules-check).

## 7. What isn't proven yet

- **The board itself.** Routing is still in progress, and the design rule check hasn't been run.
- **Charging and temperature protection.** These are calculations until the [bench checklist](../hardware/README.md#bench-checklist) passes. No battery gets connected before then.
- **Loudness.** The amplifier will run from 3.3 V instead of the breadboard's 5 V, so it may be quieter.
- **Other games.** Tetris changes few rows per frame. A fast-scrolling game would send far more, and hasn't been tested.

## 8. Next steps

1. Test-fit the real screen and settle its connector.
2. Add backlight dimming by moving the driver's PWM pin to a spare ESP32 pin.
3. Finish routing the board and run the design rule check.
4. Update the firmware for the landscape screen, battery level and charge status.
5. Build one board and work through the bench checklist.
6. Design the enclosure.
