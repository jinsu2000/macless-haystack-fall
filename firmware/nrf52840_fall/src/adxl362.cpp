#include "adxl362.h"

#include <Arduino.h>
#include <SPI.h>

#include "board_config.h"

namespace {

constexpr uint8_t REG_DEVID_AD = 0x00;
constexpr uint8_t REG_PARTID = 0x02;
constexpr uint8_t REG_XDATA_L = 0x0E;
constexpr uint8_t REG_STATUS = 0x0B;
constexpr uint8_t REG_SOFT_RESET = 0x1F;
constexpr uint8_t REG_THRESH_ACT_L = 0x20;
constexpr uint8_t REG_THRESH_ACT_H = 0x21;
constexpr uint8_t REG_TIME_ACT = 0x22;
constexpr uint8_t REG_ACT_INACT_CTL = 0x27;
constexpr uint8_t REG_INTMAP1 = 0x2A;
constexpr uint8_t REG_INTMAP2 = 0x2B;
constexpr uint8_t REG_FILTER_CTL = 0x2C;
constexpr uint8_t REG_POWER_CTL = 0x2D;

constexpr uint8_t CMD_WRITE = 0x0A;
constexpr uint8_t CMD_READ = 0x0B;
constexpr uint8_t RESET_CODE = 0x52;

constexpr uint8_t POWER_MEASUREMENT = 0x02;

// HALF_BW=1, ODR=100 Hz, range=+/-4 g. The +/-2 g range would saturate
// before the 2.5 g impact threshold used by the fall detector.
constexpr uint8_t FILTER_100HZ_4G = 0x53;

// In +/-4 g range the ADXL362 resolution is 2 mg/LSB.
constexpr int16_t MG_PER_LSB = 2;

// Activity interrupt: 500 mg, 3 samples (~30 ms at 100 Hz). A wrist moves
// often; 500 mg avoids waking on every small hand movement while still
// triggering on a 2 g fall impact.
constexpr uint8_t ACT_THRESHOLD_H = 0x01;
constexpr uint8_t ACT_THRESHOLD_L = 0xF4;
constexpr uint8_t ACT_TIME = 0x03;

// Activity-only interrupt in default mode, active high on INT1.
constexpr uint8_t ACT_INACT_CTL_ACT_ONLY = 0x01;
constexpr uint8_t INTMAP1_ACTIVE_HIGH_ACT = 0x10;

SPISettings spi_settings(1000000, MSBFIRST, SPI_MODE0);

void cs_low() { digitalWrite(PIN_ADXL_CS, LOW); }
void cs_high() { digitalWrite(PIN_ADXL_CS, HIGH); }

void write_reg(uint8_t reg, uint8_t value) {
  SPI.beginTransaction(spi_settings);
  cs_low();
  SPI.transfer(CMD_WRITE);
  SPI.transfer(reg);
  SPI.transfer(value);
  cs_high();
  SPI.endTransaction();
}

uint8_t read_reg(uint8_t reg) {
  SPI.beginTransaction(spi_settings);
  cs_low();
  SPI.transfer(CMD_READ);
  SPI.transfer(reg);
  SPI.transfer(0x00);
  uint8_t value = SPI.transfer(0x00);
  cs_high();
  SPI.endTransaction();
  return value;
}

void read_regs(uint8_t reg, uint8_t* data, uint8_t len) {
  SPI.beginTransaction(spi_settings);
  cs_low();
  SPI.transfer(CMD_READ);
  SPI.transfer(reg);
  for (uint8_t i = 0; i < len; i++) {
    data[i] = SPI.transfer(0x00);
  }
  cs_high();
  SPI.endTransaction();
}

int16_t sign_extend_12(uint8_t low, uint8_t high) {
  int16_t value = static_cast<int16_t>((static_cast<uint16_t>(high) << 8) | low);
  if (value & 0x0800) {
    value |= static_cast<int16_t>(0xF000);
  }
  return value;
}

}  // namespace

bool adxl362_begin() {
  pinMode(PIN_ADXL_CS, OUTPUT);
  cs_high();

  SPI.begin();

  write_reg(REG_SOFT_RESET, RESET_CODE);
  delay(10);

  const uint8_t part_id = read_reg(REG_PARTID);
  if (part_id != 0xF2) {
    Serial.printf("ADXL362: unexpected PARTID 0x%02X\n", part_id);
    return false;
  }

  // Standby while configuring.
  write_reg(REG_POWER_CTL, 0x00);
  write_reg(REG_FILTER_CTL, FILTER_100HZ_4G);

  write_reg(REG_THRESH_ACT_L, ACT_THRESHOLD_L);
  write_reg(REG_THRESH_ACT_H, ACT_THRESHOLD_H);
  write_reg(REG_TIME_ACT, ACT_TIME);

  write_reg(REG_ACT_INACT_CTL, ACT_INACT_CTL_ACT_ONLY);
  write_reg(REG_INTMAP1, INTMAP1_ACTIVE_HIGH_ACT);
  write_reg(REG_INTMAP2, 0x00);

  // Clear any pending interrupt before enabling measurement.
  read_reg(REG_STATUS);

  write_reg(REG_POWER_CTL, POWER_MEASUREMENT);
  delay(10);

  return true;
}

void adxl362_read(AccelSample* sample) {
  uint8_t raw[6];
  read_regs(REG_XDATA_L, raw, sizeof(raw));
  sample->x = sign_extend_12(raw[0], raw[1]) * MG_PER_LSB;
  sample->y = sign_extend_12(raw[2], raw[3]) * MG_PER_LSB;
  sample->z = sign_extend_12(raw[4], raw[5]) * MG_PER_LSB;
}

uint8_t adxl362_read_status() {
  return read_reg(REG_STATUS);
}
