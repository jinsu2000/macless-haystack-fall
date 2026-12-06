#pragma once

#include <stdint.h>

struct AccelSample {
  int16_t x;
  int16_t y;
  int16_t z;
};

// Returns true when the ADXL362 was found and configured.
bool adxl362_begin();

// Reads one 3-axis sample. Units are mg (the driver configures +/-4 g,
// where 1 LSB = 2 mg).
void adxl362_read(AccelSample* sample);

// Reads and clears the ADXL362 status register. Call after an activity
// interrupt so the INT pin is deasserted.
uint8_t adxl362_read_status();
