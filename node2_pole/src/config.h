#pragma once
// Node 2 (street pole) configuration.

// ---- Identity / backup contact ----
#define POLE_ID "POLE-07"
#define POLE_LAT 7.717500  // fixed installation position of this pole
#define POLE_LON 81.700800
#define BACKUP_NUMBER "+94770000000"  // guardian / police control room

// ---- Pins ----
#define PIN_I2C_SDA 21
#define PIN_I2C_SCL 22
#define PIN_SIREN 25
#define PIN_STROBE_A 26
#define PIN_STROBE_B 33
#define PIN_LISTEN_LED 27
#define PIN_BUTTON 4
#define PIN_GSM_RX 14  // SIM800L TX -> ESP32 RX1
#define PIN_GSM_TX 13
#define GSM_BAUD 9600

// ---- Behaviour ----
#define SIREN_HOLD_MS 60000     // keep sounding this long after the last alert packet
#define SIREN_LOW_HZ 1800       // two-tone wail
#define SIREN_HIGH_HZ 2600
#define SIREN_STEP_MS 250
#define TEST_HOLD_MS 2000       // hold button 2 s = inject self-test alert
#define SEEN_ALERTS 8           // remembered (device, alert) pairs for de-duplication
#define SMS_MAX_ATTEMPTS 3
#define SMS_RETRY_MS 20000
