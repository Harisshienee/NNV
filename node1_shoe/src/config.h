#pragma once
// Node 1 (shoe wearable) configuration. All detection thresholds live here so they can be
// tuned from the false-trigger tests in TEST_PLAN.md.

// ---- Guardian contact ----
#define GUARDIAN_NUMBER "+94770000000"  // replace with the real guardian's number

// ---- Pins ----
#define PIN_I2C_SDA 21
#define PIN_I2C_SCL 22
#define PIN_BUTTON 4
#define PIN_LED 2
#define PIN_BUZZER 25
#define PIN_GPS_RX 16  // NEO-8M TX -> ESP32 RX2
#define PIN_GPS_TX 17
#define PIN_GSM_RX 14  // SIM800L TX -> ESP32 RX1
#define PIN_GSM_TX 27
#define GPS_BAUD 9600
#define GSM_BAUD 9600

// ---- Distress detection (total acceleration, in g) ----
#define SAMPLE_PERIOD_MS 20  // 50 Hz
#if NNV_SIMULATION
#define IMPACT_G 1.8f  // Wokwi MPU6050 sliders top out at +-2 g
#else
#define IMPACT_G 2.5f  // starting value; tune with walking/running logs
#endif
#define IMPACT_RELEASE_G 1.3f      // must drop below this before the next impact counts
#define IMPACT_DEBOUNCE_MS 150     // ignore ringing after an impact
#define STOMP_COUNT 3              // impacts that make a deliberate stomp pattern
#define STOMP_WINDOW_MS 2500       // ...within this window
#define FREEFALL_G 0.4f            // below this the wearer is falling
#define FREEFALL_MIN_MS 80         // ...for at least this long
#define FALL_IMPACT_WINDOW_MS 1000 // impact must follow free fall within this time

// ---- User interaction ----
#define PANIC_HOLD_MS 1000   // manual trigger: hold PANIC for 1 s
#define CANCEL_HOLD_MS 3000  // hold 3 s during an alert to cancel it
#define COUNTDOWN_MS 5000    // automatic triggers can be cancelled during this time

// ---- Alert paths ----
#define BROADCAST_INTERVAL_MS 1000
#define CANCEL_REPEATS 3
#define SMS_MAX_ATTEMPTS 3
#define SMS_RETRY_MS 20000
#define GPS_FRESH_MS 5000

// ---- Simulation defaults (Batticaloa, Sri Lanka) ----
#define SIM_LAT 7.717000
#define SIM_LON 81.700000
