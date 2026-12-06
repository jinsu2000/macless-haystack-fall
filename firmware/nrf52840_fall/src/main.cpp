#include <Arduino.h>
#include <bluefruit.h>
#include <string.h>

#include "adxl362.h"
#include "board_config.h"
#include "keys.h"

#if FALL_KEY_COUNT < 2
#error "At least 2 keys are required: index 0 is the fall key, 1..N-1 are normal keys."
#endif

namespace {

// Wrist-worn fall detection thresholds (mg^2).
//
// Wrist placement sees more hand motion than the waist/chest, so the impact
// threshold is lowered to 2.0 g (the IEEE wrist-watch study uses Ac > 2 g for
// elderly/light falls), while a stillness + orientation check suppresses ADL
// false positives. Free-fall is relaxed to 0.6 g because a wrist may not reach
// the 0.5 g often used for waist-mounted sensors.
constexpr int64_t FREEFALL_MG2 = 360000LL;    // 0.6 g
constexpr int64_t IMPACT_MG2 = 4000000LL;     // 2.0 g
constexpr int64_t STILL_MG2 = 1440000LL;      // 1.2 g

volatile bool g_motion = false;
uint8_t g_normal_key = 1;
uint32_t g_last_key_change = 0;
bool g_fall_mode = false;
uint32_t g_fall_started = 0;
uint32_t g_last_beep = 0;
uint8_t g_beep_toggles = 0;
bool g_buzzer_on = false;
uint32_t g_last_detection_end = 0;
AccelSample g_last_orientation = {0, 0, 0};
bool g_have_orientation = false;
uint32_t g_last_orientation_update = 0;
bool g_sensor_ready = false;

void onMotion() {
  g_motion = true;
}

void buzzerWrite(bool on) {
#if BUZZER_ACTIVE_HIGH
  digitalWrite(PIN_BUZZER, on ? HIGH : LOW);
#else
  digitalWrite(PIN_BUZZER, on ? LOW : HIGH);
#endif
}

void advertiseKey(uint8_t index) {
  if (index >= FALL_KEY_COUNT) {
    return;
  }

  const uint8_t* key = FALL_KEYS[index];

  // Apple Offline Finding advertisement, 31 bytes total.
  uint8_t adv[31] = {
      0x1E,       // Length (30)
      0xFF,       // Manufacturer Specific Data
      0x4C, 0x00, // Apple
      0x12, 0x19, // Offline Finding type and length
      0x00,       // State
  };
  memcpy(&adv[7], &key[6], 22);
  adv[29] = key[0] >> 6; // First two bits
  adv[30] = 0x00;        // Hint

  ble_gap_addr_t addr;
  memset(&addr, 0, sizeof(addr));
  addr.addr_type = BLE_GAP_ADDR_TYPE_RANDOM_STATIC;
  addr.addr[5] = key[0] | 0xC0;
  addr.addr[4] = key[1];
  addr.addr[3] = key[2];
  addr.addr[2] = key[3];
  addr.addr[1] = key[4];
  addr.addr[0] = key[5];

  Bluefruit.Advertising.stop();
  if (!Bluefruit.setAddr(&addr)) {
    Serial.println("Failed to set BLE address");
  }
  Bluefruit.Advertising.clearData();
  if (!Bluefruit.Advertising.setData(adv, sizeof(adv))) {
    Serial.println("Failed to set advertising data");
  }
  if (!Bluefruit.Advertising.start(0)) {
    Serial.println("Failed to start advertising");
  }

  Serial.printf("Advertising key %u (%02X %02X...)\n", index, key[0], key[1]);
}

int64_t magnitudeSquared(const AccelSample& s) {
  const int64_t x = s.x;
  const int64_t y = s.y;
  const int64_t z = s.z;
  return x * x + y * y + z * z;
}

bool orientationChanged(const AccelSample& before, const AccelSample& after) {
  const int64_t ax = before.x, ay = before.y, az = before.z;
  const int64_t bx = after.x, by = after.y, bz = after.z;
  const int64_t dot = ax * bx + ay * by + az * bz;
  const int64_t na = ax * ax + ay * ay + az * az;
  const int64_t nb = bx * bx + by * by + bz * bz;
  if (na == 0 || nb == 0) {
    return false;
  }
  // cos(50 degrees)^2 ~= 0.413. A 50 degree change is less sensitive to
  // ordinary wrist rotation than 45 degrees.
  return (dot * dot * 1000) < (na * nb * 413);
}

// A simple threshold-based fall detector:
//   - impact > 2.5 g,
//   - followed by > 45 degree orientation change, or
//   - free-fall observed and the device is still after the impact.
bool detectFall() {
  enum State { IDLE, FREEFALL, IMPACT };
  State state = IDLE;
  uint32_t freefall_at = 0;
  uint32_t impact_at = 0;
  bool saw_freefall = false;
  bool have_good = g_have_orientation;
  AccelSample last_good = g_last_orientation;

  const uint32_t started = millis();
  while (millis() - started < 4000) {
    AccelSample sample;
    adxl362_read(&sample);
    const int64_t mag2 = magnitudeSquared(sample);
    const uint32_t now = millis();

    // Remember a stable pre-impact orientation. Do not overwrite it after
    // the impact, otherwise the post-fall orientation becomes the reference.
    if (state == IDLE && mag2 > 490000LL && mag2 < 1690000LL) {
      last_good = sample;
      have_good = true;
    }

    switch (state) {
      case IDLE:
        if (mag2 < FREEFALL_MG2) {
          state = FREEFALL;
          freefall_at = now;
          saw_freefall = true;
        } else if (mag2 > IMPACT_MG2) {
          state = IMPACT;
          impact_at = now;
        }
        break;

      case FREEFALL:
        if (now - freefall_at > 500) {
          state = IDLE;
        } else if (mag2 > IMPACT_MG2) {
          state = IMPACT;
          impact_at = now;
        }
        break;

      case IMPACT:
        if (now - impact_at > 1500) {
          const bool changed = have_good && orientationChanged(last_good, sample);
          const bool still_after_freefall = saw_freefall && mag2 < STILL_MG2;
          if (changed || still_after_freefall) {
            return true;
          }
          state = IDLE;
        }
        break;
    }

    delay(10);
  }

  return false;
}

void enterFallMode() {
  g_fall_mode = true;
  g_fall_started = millis();
  g_beep_toggles = 30;  // ~15 seconds of beeping; button cancels
  g_last_beep = millis();
  g_buzzer_on = false;

  advertiseKey(FALL_KEY_INDEX);

  Serial.println("FALL DETECTED - fall key active");
}

void exitFallMode() {
  g_fall_mode = false;
  g_beep_toggles = 0;
  buzzerWrite(false);
  g_buzzer_on = false;

  g_normal_key = 1;
  advertiseKey(g_normal_key);
  g_last_key_change = millis();

  Serial.println("Fall mode cleared");
}

void handleFallMode() {
  if (millis() - g_fall_started > FALL_MODE_MS) {
    exitFallMode();
    return;
  }

  if (g_beep_toggles > 0 && millis() - g_last_beep > 250) {
    g_last_beep = millis();
    g_buzzer_on = !g_buzzer_on;
    buzzerWrite(g_buzzer_on);
    g_beep_toggles--;
    if (g_beep_toggles == 0) {
      buzzerWrite(false);
      g_buzzer_on = false;
    }
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("Macless Haystack fall detector starting");
#ifdef FALL_KEYS_PLACEHOLDER
  Serial.println("WARNING: placeholder keys - generate src/keys.h before use");
#endif

  pinMode(PIN_BUZZER, OUTPUT);
  buzzerWrite(false);
  pinMode(PIN_BUTTON, INPUT_PULLUP);

  Bluefruit.begin();
  Bluefruit.autoConnLed(false);
  Bluefruit.setTxPower(4);

  Bluefruit.Advertising.setType(
      BLE_GAP_ADV_TYPE_NONCONNECTABLE_NONSCANNABLE_UNDIRECTED);
  Bluefruit.Advertising.setFastTimeout(0);
  Bluefruit.Advertising.setInterval(ADV_INTERVAL_UNITS, ADV_INTERVAL_UNITS);

  if (!adxl362_begin()) {
    Serial.println("ADXL362 init failed - fall detection disabled");
  } else {
    pinMode(PIN_ADXL_INT, INPUT);
    attachInterrupt(digitalPinToInterrupt(PIN_ADXL_INT), onMotion, RISING);
    g_sensor_ready = true;
    Serial.println("ADXL362 ready");
  }

  advertiseKey(g_normal_key);
  g_last_key_change = millis();
}

void loop() {
  if (digitalRead(PIN_BUTTON) == LOW) {
    if (g_fall_mode) {
      exitFallMode();
    }
    delay(300);
  }

  if (g_fall_mode) {
    handleFallMode();
    delay(50);
    return;
  }

  // Keep a low-rate orientation reference so an impact-only wake-up can still
  // compare against the pre-fall posture.
  if (g_sensor_ready && millis() - g_last_orientation_update > 1000) {
    AccelSample sample;
    adxl362_read(&sample);
    const int64_t mag2 = magnitudeSquared(sample);
    if (mag2 > 490000LL && mag2 < 1690000LL) {
      g_last_orientation = sample;
      g_have_orientation = true;
    }
    g_last_orientation_update = millis();
  }

  if (g_sensor_ready && g_motion) {
    g_motion = false;
    adxl362_read_status();

    if (millis() - g_last_detection_end > 2000) {
      if (detectFall()) {
        enterFallMode();
      }
      g_last_detection_end = millis();
    }
  }

  if (millis() - g_last_key_change > NORMAL_KEY_INTERVAL_MS) {
    if (FALL_KEY_COUNT > 2) {
      g_normal_key = 1 + (g_normal_key % (FALL_KEY_COUNT - 1));
    } else {
      g_normal_key = 1;
    }
    advertiseKey(g_normal_key);
    g_last_key_change = millis();
  }

  delay(100);
}
