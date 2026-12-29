/*
  ESP32-S3 Game Boy Tetris - Fixed Audio + Video
  ------------------------------------------------
  Loads /tetris.gb from microSD
  Emulates original Game Boy using Peanut-GB
  Displays the full 160x144 framebuffer centered on the ST7789
  Reads eight physical buttons

  Includes Game Boy audio through a MAX98357A I2S amplifier.

  Required files in this sketch folder:
    ESP32_Tetris_AudioVideo_Fixed.ino
    peanut_gb.h

  SD card:
    /tetris.gb
*/

#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <ESP_I2S.h>
#include "src/gb_apu/Gb_Apu.h"
#include "src/gb_apu/Multi_Buffer.h"

// Game Boy and audio timing remain approximately 59.7 Hz. Video compares each
// completed framebuffer with the last displayed frame and transfers only
// changed row groups, avoiding repeated SPI traffic for static Tetris pixels.
constexpr bool AUDIO_ONLY_DIAGNOSTIC = false;
constexpr bool ENABLE_PERIODIC_TELEMETRY = false;
constexpr uint32_t TELEMETRY_INTERVAL_FRAMES = 300;

// Peanut-GB configuration
#define ENABLE_LCD 1
#define ENABLE_SOUND 1
#define PEANUT_GB_12_COLOUR 0

uint8_t audio_read(const uint16_t address);
void audio_write(const uint16_t address, const uint8_t value);

#include "peanut_gb.h"

// ======================================================
// TFT AND SHARED SPI
// ======================================================

#define TFT_CS    10
#define TFT_DC     9
#define TFT_RST   14

#define SPI_MOSI  11
#define SPI_MISO  13
#define SPI_SCLK  12

// ======================================================
// MICROSD
// ======================================================

#define SD_CS      8

// ======================================================
// I2S AMPLIFIER — MAX98357A
// ======================================================

#define I2S_BCLK   5
#define I2S_LRC    6
#define I2S_DOUT   7

// ======================================================
// GAME BOY BUTTONS
// Button wiring: GPIO ---- pushbutton ---- GND
// ======================================================

#define BUTTON_START   4
#define BUTTON_UP      1
#define BUTTON_DOWN    2
#define BUTTON_LEFT   15
#define BUTTON_RIGHT  16
#define BUTTON_A      17
#define BUTTON_B      18
#define BUTTON_SELECT 21

// ======================================================
// DISPLAY GEOMETRY
// ======================================================

constexpr int GB_WIDTH  = 160;
constexpr int GB_HEIGHT = 144;

// Screen is 240x320 in portrait orientation.
constexpr int SCREEN_X = (240 - GB_WIDTH) / 2;   // 40
constexpr int SCREEN_Y = (320 - GB_HEIGHT) / 2;  // 88

constexpr uint32_t GAME_BOY_FRAME_US = 16742;

// ======================================================
// OBJECTS
// ======================================================

SPIClass spi(FSPI);

Adafruit_ST7789 tft(
  &spi,
  TFT_CS,
  TFT_DC,
  TFT_RST
);

gb_s gameboy;
I2SClass i2s;
Gb_Apu gbApu;
Stereo_Buffer gbAudioBuffer;

constexpr uint32_t AUDIO_SAMPLE_RATE = 32000;
constexpr uint32_t GAME_BOY_CLOCK_RATE = 4194304;
constexpr size_t AUDIO_BLOCK_SAMPLES = 1200;
constexpr UBaseType_t AUDIO_QUEUE_BLOCKS = 8;
constexpr UBaseType_t AUDIO_PREFILL_BLOCKS = 4;

struct AudioBlock {
  size_t count;
  blip_sample_t samples[AUDIO_BLOCK_SAMPLES];
};

QueueHandle_t audioQueue = nullptr;
TaskHandle_t audioTaskHandle = nullptr;

// Keep the ~2.4 KB PCM work blocks out of the FreeRTOS task stacks. The queue
// copies each completed producer block, so these two buffers are independently
// owned by the emulator loop and the I2S consumer task.
AudioBlock producerAudioBlock;
AudioBlock consumerAudioBlock;

// The queue never discards audio. These counters expose queue pressure and I2S
// stalls so they can be correlated with audible clicks or timing misses.
volatile uint32_t audioQueueEmptyWaits = 0;
volatile uint32_t i2sZeroWriteEvents = 0;
volatile uint32_t audioBlocksWritten = 0;

uint32_t queueFullEvents = 0;
uint64_t queueWaitUsTotal = 0;
uint32_t queueWaitUsMax = 0;
UBaseType_t queueHighWater = 0;

uint32_t telemetryFrames = 0;
uint32_t slowFrames = 0;
uint64_t frameWorkUsTotal = 0;
uint32_t frameWorkUsMax = 0;
uint64_t emulationUsTotal = 0;
uint32_t emulationUsMax = 0;
uint64_t audioBuildUsTotal = 0;
uint32_t audioBuildUsMax = 0;
uint64_t displayUsTotal = 0;
uint32_t displayUsMax = 0;
uint32_t displayFramesRendered = 0;
uint64_t dirtyRowsTotal = 0;
uint32_t dirtyRowsMax = 0;

// ======================================================
// ROM AND CARTRIDGE RAM
// ======================================================

uint8_t *romData = nullptr;
size_t romSize = 0;

uint8_t *cartRam = nullptr;
size_t cartRamSize = 0;

// 160 x 144 x 2 bytes = 46,080 bytes.
uint16_t frameBuffer[GB_WIDTH * GB_HEIGHT];
uint16_t displayedFrameBuffer[GB_WIDTH * GB_HEIGHT];
bool forceFullDisplayUpdate = true;

// Original Game Boy shades converted to RGB565 and byte-swapped in memory.
// This lets ESP32 SPI send the framebuffer directly without swapping all
// 23,040 pixels during every physical display transfer.
const uint16_t gbPalette[4] = {
  0xFFFF, // White
  0x55AD, // Light gray (wire value 0xAD55)
  0xAA52, // Dark gray (wire value 0x52AA)
  0x0000  // Black
};

// 160 × 144 × 2 bytes = 46,080 bytes
// ======================================================
// DISPLAY HELPERS
// ======================================================

void showMessage(
  const String &title,
  const String &message,
  uint16_t titleColor = ST77XX_YELLOW
) {
  if (AUDIO_ONLY_DIAGNOSTIC) {
    Serial.println(title);
    Serial.println(message);
    return;
  }

  tft.fillScreen(ST77XX_BLACK);

  tft.setTextWrap(true);

  tft.setCursor(10, 20);
  tft.setTextColor(titleColor);
  tft.setTextSize(2);
  tft.println(title);

  tft.drawLine(10, 50, 230, 50, ST77XX_WHITE);

  tft.setCursor(10, 70);
  tft.setTextColor(ST77XX_WHITE);
  tft.setTextSize(1);
  tft.println(message);
}

void fatalError(
  const String &title,
  const String &message
) {
  Serial.println();
  Serial.println(title);
  Serial.println(message);

  showMessage(title, message, ST77XX_RED);
  Serial.flush();

  while (true) {
    delay(1000);
  }
}

// ======================================================
// ROM LOADING
// ======================================================

bool loadRomFromSD(const char *path) {
  File romFile = SD.open(path, FILE_READ);

  if (!romFile) {
    Serial.print("Could not open ROM: ");
    Serial.println(path);
    return false;
  }

  romSize = romFile.size();

  Serial.print("ROM size: ");
  Serial.print(romSize);
  Serial.println(" bytes");

  if (romSize < 0x150) {
    Serial.println("ROM file is too small to be valid.");
    romFile.close();
    return false;
  }

  // Preserve the original PSRAM-first ROM-loading behavior for a clean
  // display-workload isolation test.
  romData = static_cast<uint8_t *>(
    heap_caps_malloc(
      romSize,
      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
    )
  );

  if (romData == nullptr) {
    Serial.println("PSRAM allocation failed; trying ordinary RAM.");
    romData = static_cast<uint8_t *>(malloc(romSize));
  }

  if (romData == nullptr) {
    Serial.println("Could not allocate memory for ROM.");
    romFile.close();
    return false;
  }

  size_t bytesRead = romFile.read(romData, romSize);
  romFile.close();

  digitalWrite(SD_CS, HIGH);

  if (bytesRead != romSize) {
    Serial.print("Only read ");
    Serial.print(bytesRead);
    Serial.print(" of ");
    Serial.print(romSize);
    Serial.println(" bytes.");

    free(romData);
    romData = nullptr;
    romSize = 0;

    return false;
  }

  Serial.println("ROM loaded successfully.");
  return true;
}

// ======================================================
// PEANUT-GB CALLBACKS
// ======================================================

uint8_t gbRomRead(
  gb_s *gb,
  const uint_fast32_t address
) {
  (void)gb;

  if (romData == nullptr || address >= romSize) {
    return 0xFF;
  }

  return romData[address];
}

uint8_t gbCartRamRead(
  gb_s *gb,
  const uint_fast32_t address
) {
  (void)gb;

  if (cartRam == nullptr || address >= cartRamSize) {
    return 0xFF;
  }

  return cartRam[address];
}

void gbCartRamWrite(
  gb_s *gb,
  const uint_fast32_t address,
  const uint8_t value
) {
  (void)gb;

  if (cartRam == nullptr || address >= cartRamSize) {
    return;
  }

  cartRam[address] = value;
}

void gbError(
  gb_s *gb,
  const gb_error_e error,
  const uint16_t address
) {
  (void)gb;

  Serial.print("Game Boy emulator error ");
  Serial.print(static_cast<int>(error));
  Serial.print(" at address 0x");
  Serial.println(address, HEX);

  showMessage(
    "EMULATOR ERROR",
    "Error code: " + String(static_cast<int>(error)) +
    "\nAddress: 0x" + String(address, HEX),
    ST77XX_RED
  );

  while (true) {
    delay(1000);
  }
}

uint8_t audio_read(const uint16_t address) {
  return static_cast<uint8_t>(
    gbApu.read_register(gameboy.audio_cycles, address)
  );
}

void audio_write(const uint16_t address, const uint8_t value) {
  gbApu.write_register(gameboy.audio_cycles, address, value);
}

void audioOutputTask(void *parameter) {
  (void)parameter;

  // Build a real jitter reserve before starting playback. Previously the
  // consumer immediately removed each block, leaving the queue at depth 0-1
  // and making any brief USB/serial or scheduler stall audible.
  while (uxQueueMessagesWaiting(audioQueue) < AUDIO_PREFILL_BLOCKS) {
    vTaskDelay(pdMS_TO_TICKS(1));
  }

  while (true) {
    if (uxQueueMessagesWaiting(audioQueue) == 0) {
      ++audioQueueEmptyWaits;
    }

    if (xQueueReceive(
          audioQueue,
          &consumerAudioBlock,
          portMAX_DELAY
        ) == pdTRUE) {
      const uint8_t *data =
        reinterpret_cast<const uint8_t *>(consumerAudioBlock.samples);
      size_t remaining =
        consumerAudioBlock.count * sizeof(consumerAudioBlock.samples[0]);

      while (remaining > 0) {
        size_t written = i2s.write(data, remaining);
        if (written == 0) {
          ++i2sZeroWriteEvents;
          vTaskDelay(1);
          continue;
        }
        data += written;
        remaining -= written;
      }

      ++audioBlocksWritten;
    }
  }
}

// Peanut-GB sends one 160-pixel scanline at a time.
void gbDrawLine(
  gb_s *gb,
  const uint8_t *pixels,
  const uint_fast8_t line
) {
  (void)gb;

  if (line >= GB_HEIGHT) {
    return;
  }

  uint16_t *destination =
    &frameBuffer[static_cast<size_t>(line) * GB_WIDTH];

  for (int x = 0; x < GB_WIDTH; ++x) {
    uint8_t shade = pixels[x] & LCD_COLOUR;
    destination[x] = gbPalette[shade];
  }
}

uint16_t pushChangedRowsToTft() {
  bool transactionOpen = false;
  uint16_t rowsWritten = 0;
  int row = 0;

  while (row < GB_HEIGHT) {
    const uint16_t *currentRow = &frameBuffer[row * GB_WIDTH];
    const uint16_t *displayedRow = &displayedFrameBuffer[row * GB_WIDTH];
    bool rowChanged = forceFullDisplayUpdate ||
      memcmp(currentRow, displayedRow, GB_WIDTH * sizeof(uint16_t)) != 0;

    if (!rowChanged) {
      ++row;
      continue;
    }

    int firstChangedRow = row;
    ++row;

    while (row < GB_HEIGHT) {
      currentRow = &frameBuffer[row * GB_WIDTH];
      displayedRow = &displayedFrameBuffer[row * GB_WIDTH];
      rowChanged = forceFullDisplayUpdate ||
        memcmp(currentRow, displayedRow, GB_WIDTH * sizeof(uint16_t)) != 0;

      if (!rowChanged) {
        break;
      }
      ++row;
    }

    int changedRowCount = row - firstChangedRow;
    uint16_t *source = &frameBuffer[firstChangedRow * GB_WIDTH];

    if (!transactionOpen) {
      digitalWrite(SD_CS, HIGH);
      tft.startWrite();
      transactionOpen = true;
    }

    tft.setAddrWindow(
      SCREEN_X,
      SCREEN_Y + firstChangedRow,
      GB_WIDTH,
      changedRowCount
    );
    tft.writePixels(
      source,
      static_cast<uint32_t>(GB_WIDTH) * changedRowCount,
      true,
      true
    );

    memcpy(
      &displayedFrameBuffer[firstChangedRow * GB_WIDTH],
      source,
      static_cast<size_t>(GB_WIDTH) * changedRowCount * sizeof(uint16_t)
    );
    rowsWritten += changedRowCount;
  }

  if (transactionOpen) {
    tft.endWrite();
  }

  forceFullDisplayUpdate = false;
  return rowsWritten;
}

// ======================================================
// INPUT
// ======================================================

void initializeButtons() {
  pinMode(BUTTON_START,  INPUT_PULLUP);
  pinMode(BUTTON_SELECT, INPUT_PULLUP);

  pinMode(BUTTON_UP,    INPUT_PULLUP);
  pinMode(BUTTON_DOWN,  INPUT_PULLUP);
  pinMode(BUTTON_LEFT,  INPUT_PULLUP);
  pinMode(BUTTON_RIGHT, INPUT_PULLUP);

  pinMode(BUTTON_A, INPUT_PULLUP);
  pinMode(BUTTON_B, INPUT_PULLUP);
}

void updateJoypad() {
  /*
    Peanut-GB uses active-low joypad bits:

      1 = released
      0 = pressed
  */

  uint8_t joypad = 0xFF;

  if (digitalRead(BUTTON_A) == LOW) {
    joypad &= static_cast<uint8_t>(~JOYPAD_A);
  }

  if (digitalRead(BUTTON_B) == LOW) {
    joypad &= static_cast<uint8_t>(~JOYPAD_B);
  }

  if (digitalRead(BUTTON_START) == LOW) {
    joypad &= static_cast<uint8_t>(~JOYPAD_START);
  }

  if (digitalRead(BUTTON_SELECT) == LOW) {
    joypad &= static_cast<uint8_t>(~JOYPAD_SELECT);
  }

  if (digitalRead(BUTTON_UP) == LOW) {
    joypad &= static_cast<uint8_t>(~JOYPAD_UP);
  }

  if (digitalRead(BUTTON_DOWN) == LOW) {
    joypad &= static_cast<uint8_t>(~JOYPAD_DOWN);
  }

  if (digitalRead(BUTTON_LEFT) == LOW) {
    joypad &= static_cast<uint8_t>(~JOYPAD_LEFT);
  }

  if (digitalRead(BUTTON_RIGHT) == LOW) {
    joypad &= static_cast<uint8_t>(~JOYPAD_RIGHT);
  }

  gameboy.direct.joypad = joypad;
}

// ======================================================
// EMULATOR INITIALIZATION
// ======================================================

void initializeGameBoy() {
  gb_init_error_e initializationResult = gb_init(
    &gameboy,
    gbRomRead,
    gbCartRamRead,
    gbCartRamWrite,
    gbError,
    nullptr
  );

  if (initializationResult != GB_INIT_NO_ERROR) {
    String explanation;

    switch (initializationResult) {
      case GB_INIT_CARTRIDGE_UNSUPPORTED:
        explanation = "Unsupported cartridge type.";
        break;

      case GB_INIT_INVALID_CHECKSUM:
        explanation = "ROM header checksum is invalid.";
        break;

      default:
        explanation = "Unknown initialization error.";
        break;
    }

    fatalError(
      "ROM ERROR",
      explanation +
      "\n\nConfirm the file is an original Game Boy .gb ROM."
    );
  }

  gb_init_lcd(&gameboy, gbDrawLine);

  size_t requiredSaveSize = 0;

  if (
    gb_get_save_size_s(
      &gameboy,
      &requiredSaveSize
    ) == 0 &&
    requiredSaveSize > 0
  ) {
    cartRam = static_cast<uint8_t *>(
      heap_caps_malloc(
        requiredSaveSize,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
      )
    );

    if (cartRam == nullptr) {
      cartRam = static_cast<uint8_t *>(
        malloc(requiredSaveSize)
      );
    }

    if (cartRam == nullptr) {
      fatalError(
        "MEMORY ERROR",
        "Could not allocate cartridge RAM."
      );
    }

    cartRamSize = requiredSaveSize;
    memset(cartRam, 0xFF, cartRamSize);
  }

  char romTitle[17];
  gb_get_rom_name(&gameboy, romTitle);

  Serial.print("Game title: ");
  Serial.println(romTitle);

  Serial.print("Cartridge RAM: ");
  Serial.print(cartRamSize);
  Serial.println(" bytes");
}

void printTelemetry(bool force = false) {
  if (telemetryFrames == 0 ||
      (!force && telemetryFrames < TELEMETRY_INTERVAL_FRAMES)) {
    return;
  }

  Serial.printf(
    "DIAG frames=%lu late=%lu work_us=%llu/%lu emu_us=%llu/%lu "
    "audio_us=%llu/%lu video=%lu rows=%llu/%lu@%llu/%lu q=%u/%u "
    "full=%lu wait_us=%llu/%lu "
    "empty=%lu blocks=%lu i2s0=%lu drops=0\n",
    static_cast<unsigned long>(telemetryFrames),
    static_cast<unsigned long>(slowFrames),
    static_cast<unsigned long long>(frameWorkUsTotal / telemetryFrames),
    static_cast<unsigned long>(frameWorkUsMax),
    static_cast<unsigned long long>(emulationUsTotal / telemetryFrames),
    static_cast<unsigned long>(emulationUsMax),
    static_cast<unsigned long long>(audioBuildUsTotal / telemetryFrames),
    static_cast<unsigned long>(audioBuildUsMax),
    static_cast<unsigned long>(displayFramesRendered),
    static_cast<unsigned long long>(
      displayFramesRendered == 0 ? 0 : dirtyRowsTotal / displayFramesRendered
    ),
    static_cast<unsigned long>(dirtyRowsMax),
    static_cast<unsigned long long>(
      displayFramesRendered == 0 ? 0 : displayUsTotal / displayFramesRendered
    ),
    static_cast<unsigned long>(displayUsMax),
    static_cast<unsigned>(uxQueueMessagesWaiting(audioQueue)),
    static_cast<unsigned>(queueHighWater),
    static_cast<unsigned long>(queueFullEvents),
    static_cast<unsigned long long>(queueWaitUsTotal),
    static_cast<unsigned long>(queueWaitUsMax),
    static_cast<unsigned long>(audioQueueEmptyWaits),
    static_cast<unsigned long>(audioBlocksWritten),
    static_cast<unsigned long>(i2sZeroWriteEvents)
  );

  telemetryFrames = 0;
  slowFrames = 0;
  frameWorkUsTotal = 0;
  frameWorkUsMax = 0;
  emulationUsTotal = 0;
  emulationUsMax = 0;
  audioBuildUsTotal = 0;
  audioBuildUsMax = 0;
  displayUsTotal = 0;
  displayUsMax = 0;
  displayFramesRendered = 0;
  dirtyRowsTotal = 0;
  dirtyRowsMax = 0;
}

// ======================================================
// SETUP
// ======================================================

void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println();
  Serial.println("==============================");
  Serial.println("ESP32-S3 Game Boy fixed audio + video");
  Serial.println("==============================");
  Serial.println("LCD emulation: ON");
  Serial.println("Pixel conversion: ON");
  Serial.println("TFT refresh: dirty rows at Game Boy frame cadence");
  Serial.println("ROM target: original PSRAM-first path");
  Serial.println("Audio queue policy: lossless blocking/backpressure");
  Serial.println("Audio prebuffer: 4 blocks");
  Serial.println("Periodic telemetry: OFF for uninterrupted listening");
  Serial.print("Previous reset reason: ");
  Serial.println(static_cast<int>(esp_reset_reason()));
  Serial.print("Free internal RAM at startup: ");
  Serial.println(
    heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
  );

  pinMode(TFT_CS, OUTPUT);
  pinMode(SD_CS, OUTPUT);

  digitalWrite(TFT_CS, HIGH);
  digitalWrite(SD_CS, HIGH);

  initializeButtons();

  blargg_err_t audioError = gbAudioBuffer.set_sample_rate(AUDIO_SAMPLE_RATE);
  if (audioError != nullptr) {
    fatalError("AUDIO ERROR", String("Gb_Snd_Emu: ") + audioError);
  }

  gbAudioBuffer.clock_rate(GAME_BOY_CLOCK_RATE);
  gbAudioBuffer.bass_freq(80);
  gbApu.output(
    gbAudioBuffer.center(),
    gbAudioBuffer.left(),
    gbAudioBuffer.right()
  );
  gbApu.volume(0.70);

  i2s.setPins(I2S_BCLK, I2S_LRC, I2S_DOUT);
  if (!i2s.begin(
        I2S_MODE_STD,
        AUDIO_SAMPLE_RATE,
        I2S_DATA_BIT_WIDTH_16BIT,
        I2S_SLOT_MODE_STEREO)) {
    fatalError("I2S ERROR", "Could not initialize MAX98357A audio output.");
  }
  Serial.println("I2S initialized.");

  audioQueue = xQueueCreate(AUDIO_QUEUE_BLOCKS, sizeof(AudioBlock));
  if (audioQueue == nullptr) {
    fatalError("AUDIO ERROR", "Could not allocate the audio buffer queue.");
  }
  Serial.println("Lossless audio queue allocated.");

  if (xTaskCreatePinnedToCore(
        audioOutputTask,
        "audio-output",
        8192,
        nullptr,
        3,
        &audioTaskHandle,
        0) != pdPASS) {
    fatalError("AUDIO ERROR", "Could not start the audio output task.");
  }
  Serial.println("Audio output task started.");

  // Shared FSPI bus:
  // SCLK = 12, MISO = 13, MOSI = 11
  spi.begin(
    SPI_SCLK,
    SPI_MISO,
    SPI_MOSI
  );

  // Known-good ST7789 setup on the shared FSPI bus.
  tft.init(240, 320);
  tft.setRotation(0);
  tft.setSPISpeed(40000000);
  tft.setTextWrap(true);

  showMessage(
    "GAME BOY",
    "Initializing..."
  );

  // Start SD conservatively at 10 MHz for breadboard wiring.
  if (!SD.begin(SD_CS, spi, 10000000)) {
    fatalError(
      "SD ERROR",
      "Could not mount SD card.\n\nCheck wiring and FAT32 format."
    );
  }

  if (SD.cardType() == CARD_NONE) {
    fatalError(
      "SD ERROR",
      "No microSD card detected."
    );
  }

  showMessage(
    "GAME BOY",
    "Loading /tetris.gb..."
  );

  if (!loadRomFromSD("/tetris.gb")) {
    fatalError(
      "ROM ERROR",
      "Could not load /tetris.gb from the SD card."
    );
  }

  initializeGameBoy();

  memset(frameBuffer, 0, sizeof(frameBuffer));
  memset(displayedFrameBuffer, 0xA5, sizeof(displayedFrameBuffer));
  forceFullDisplayUpdate = true;
  tft.fillScreen(ST77XX_BLACK);
  tft.drawRect(
    SCREEN_X - 1,
    SCREEN_Y - 1,
    GB_WIDTH + 2,
    GB_HEIGHT + 2,
    ST77XX_WHITE
  );

  Serial.println("Starting emulation.");
}

// ======================================================
// MAIN EMULATION LOOP
// ======================================================

void loop() {
  static uint32_t nextFrameDeadline = 0;
  uint32_t frameStart = micros();

  if (nextFrameDeadline == 0) {
    nextFrameDeadline = frameStart + GAME_BOY_FRAME_US;
  }

  updateJoypad();

  // Emulate one complete original Game Boy frame.
  uint32_t emulationStart = micros();
  gameboy.audio_cycles = 0;
  gb_run_frame(&gameboy);
  uint32_t emulationUs = micros() - emulationStart;

  uint32_t audioBuildStart = micros();
  bool stereoAdded = gbApu.end_frame(gameboy.audio_cycles);
  gbAudioBuffer.end_frame(gameboy.audio_cycles, stereoAdded);

  while (gbAudioBuffer.samples_avail() > 0) {
    AudioBlock &block = producerAudioBlock;
    long count = gbAudioBuffer.read_samples(
      block.samples,
      AUDIO_BLOCK_SAMPLES
    );

    if (count <= 0) {
      break;
    }

    block.count = static_cast<size_t>(count);

    // The handheld has one speaker. Mix left and right, then duplicate the
    // result into both I2S slots so SD_MODE channel selection cannot matter.
    for (size_t i = 0; i + 1 < block.count; i += 2) {
      int32_t mono = static_cast<int32_t>(block.samples[i]) +
                     static_cast<int32_t>(block.samples[i + 1]);
      mono /= 2;
      block.samples[i] = static_cast<blip_sample_t>(mono);
      block.samples[i + 1] = static_cast<blip_sample_t>(mono);
    }

    // Never discard PCM. If the queue is full, wait until the I2S task has
    // consumed a block. This preserves waveform continuity and makes audio the
    // source of backpressure instead of creating a click at every dropped block.
    bool queueWasFull = uxQueueSpacesAvailable(audioQueue) == 0;
    uint32_t queueSendStart = micros();

    if (xQueueSend(audioQueue, &block, portMAX_DELAY) != pdTRUE) {
      fatalError("AUDIO ERROR", "Could not queue a PCM block.");
    }

    uint32_t queueWaitUs = micros() - queueSendStart;
    if (queueWasFull) {
      ++queueFullEvents;
      queueWaitUsTotal += queueWaitUs;
      if (queueWaitUs > queueWaitUsMax) {
        queueWaitUsMax = queueWaitUs;
      }
    }

    UBaseType_t queueDepth = uxQueueMessagesWaiting(audioQueue);
    if (queueDepth > queueHighWater) {
      queueHighWater = queueDepth;
    }
  }

  uint32_t audioBuildUs = micros() - audioBuildStart;

  // SD and TFT share SPI. Ensure the SD card is deselected.
  digitalWrite(SD_CS, HIGH);

  uint32_t displayStart = micros();
  uint16_t dirtyRows = pushChangedRowsToTft();
  uint32_t displayUs = micros() - displayStart;

  uint32_t frameWorkUs = micros() - frameStart;
  ++telemetryFrames;
  frameWorkUsTotal += frameWorkUs;
  emulationUsTotal += emulationUs;
  audioBuildUsTotal += audioBuildUs;

  if (dirtyRows > 0) {
    ++displayFramesRendered;
    displayUsTotal += displayUs;
    dirtyRowsTotal += dirtyRows;
    if (displayUs > displayUsMax) {
      displayUsMax = displayUs;
    }
    if (dirtyRows > dirtyRowsMax) {
      dirtyRowsMax = dirtyRows;
    }
  }

  if (frameWorkUs > frameWorkUsMax) {
    frameWorkUsMax = frameWorkUs;
  }
  if (emulationUs > emulationUsMax) {
    emulationUsMax = emulationUs;
  }
  if (audioBuildUs > audioBuildUsMax) {
    audioBuildUsMax = audioBuildUs;
  }
  if (frameWorkUs > GAME_BOY_FRAME_US) {
    ++slowFrames;
  }

  if (ENABLE_PERIODIC_TELEMETRY) {
    printTelemetry(false);
  }

  if (Serial.available() > 0) {
    char command = static_cast<char>(Serial.read());
    if (command == 'd' || command == 'D') {
      printTelemetry(true);
    }
  }

  // Use an absolute deadline. If a TFT frame runs long, the following skipped
  // display frame catches up instead of adding another full 16.742 ms delay.
  int32_t remaining = static_cast<int32_t>(
    nextFrameDeadline - micros()
  );

  if (remaining > 0) {
    if (remaining >= 1000) {
      delay(remaining / 1000);
      remaining %= 1000;
    }

    if (remaining > 0) {
      delayMicroseconds(remaining);
    }
  }

  nextFrameDeadline += GAME_BOY_FRAME_US;

  // Recover cleanly after an exceptional long stall without trying to run a
  // large burst of catch-up frames.
  if (static_cast<int32_t>(micros() - nextFrameDeadline) >
      static_cast<int32_t>(GAME_BOY_FRAME_US * 4)) {
    nextFrameDeadline = micros() + GAME_BOY_FRAME_US;
  }
}
