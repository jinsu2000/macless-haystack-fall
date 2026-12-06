#pragma once

// -----------------------------------------------------------------------------
// Pin assignment
//
// Defaults follow the Adafruit Feather nRF52840 / UF2 pin numbering. Most
// "Pro Micro nRF52840" boards use the same Adafruit nRF52 bootloader, but the
// Arduino pin numbers can differ. Adjust these defines for your board.
//
// ADXL362 wiring:
//   VCC  -> 3.3V
//   GND  -> GND
//   SCLK -> SPI SCK
//   MOSI -> SPI MOSI
//   MISO -> SPI MISO
//   CS   -> PIN_ADXL_CS
//   INT1 -> PIN_ADXL_INT
//
// Buzzer: active buzzer, driven through an NPN/MOSFET. Do not drive a
// high-current buzzer directly from a GPIO.
// -----------------------------------------------------------------------------

#define PIN_ADXL_CS    10
#define PIN_ADXL_INT    9
#define PIN_BUZZER      6
#define PIN_BUTTON      5

#define BUZZER_ACTIVE_HIGH 1

// Apple Offline Finding advertising interval: 5000 ms = 8000 * 0.625 ms
#define ADV_INTERVAL_UNITS 8000

// Rotate normal keys every 30 minutes.
#define NORMAL_KEY_INTERVAL_MS (30UL * 60UL * 1000UL)

// Keep advertising the fall key for 30 minutes after a detected fall.
#define FALL_MODE_MS (30UL * 60UL * 1000UL)

// Keyfile index 0 is reserved for the fall event. Normal keys are 1..N-1.
#define FALL_KEY_INDEX 0
