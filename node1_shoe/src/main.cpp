// NNV Node 1 - hands-free wearable shoe unit.
// Detects distress from MPU6050 motion (stomp pattern / fall) or a held PANIC button, then
// raises two independent alerts: an SMS with GPS coordinates to the guardian, and an
// ESP-NOW broadcast that nearby street-pole units (Node 2) turn into an on-scene siren.

#include <Adafruit_GFX.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_SSD1306.h>
#include <Arduino.h>
#include <TinyGPSPlus.h>
#include <WiFi.h>
#include <Wire.h>
#include <esp_now.h>
#include <esp_wifi.h>

#include "alert_packet.h"
#include "config.h"
#include "sim800_sms.h"

enum State { ST_IDLE, ST_COUNTDOWN, ST_ALERT };

static const uint8_t BROADCAST_MAC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

static Adafruit_MPU6050 imu;
static Adafruit_SSD1306 oled(128, 64, &Wire, -1);
static TinyGPSPlus gps;
static HardwareSerial &gpsSerial = Serial2;
static HardwareSerial &gsmSerial = Serial1;

static bool imuOk, oledOk, espNowOk;
static uint32_t deviceId;

static State state = ST_IDLE;
static uint8_t activeTrigger = TRIG_NONE;
static uint32_t stateSince;
static uint16_t alertId;
static uint16_t txSeq;
static uint32_t txOk, txFail, lastBroadcastMs;
static float gNow = 1.0f;

static uint8_t smsAttempts;
static bool smsDelivered;
static uint32_t lastSmsAttemptMs;

static double lastLat, lastLon, simLat = SIM_LAT, simLon = SIM_LON;
static bool haveLastFix;

// ---------------------------------------------------------------- location

static GpsSource currentLocation(double &lat, double &lon) {
  if (gps.location.isValid() && gps.location.age() < GPS_FRESH_MS) {
    lat = gps.location.lat();
    lon = gps.location.lng();
    return GPS_LIVE;
  }
  if (haveLastFix) {
    lat = lastLat;
    lon = lastLon;
    return GPS_LAST_KNOWN;
  }
#if NNV_SIMULATION
  lat = simLat;
  lon = simLon;
  return GPS_SIMULATED;
#else
  lat = lon = 0;
  return GPS_NONE;
#endif
}

static void pollGps() {
  while (gpsSerial.available()) gps.encode(gpsSerial.read());
  if (gps.location.isUpdated() && gps.location.isValid()) {
    lastLat = gps.location.lat();
    lastLon = gps.location.lng();
    haveLastFix = true;
  }
}

// ---------------------------------------------------------------- feedback

static void beep(uint16_t freq, uint16_t ms) { tone(PIN_BUZZER, freq, ms); }

static void updateLed(uint32_t now) {
  bool on;
  switch (state) {
    case ST_COUNTDOWN: on = (now / 125) % 2; break;         // fast blink
    case ST_ALERT: on = (now / 400) % 2; break;             // steady blink
    default: on = (now % 3000) < 60; break;                 // heartbeat
  }
  digitalWrite(PIN_LED, on);
}

// ---------------------------------------------------------------- ESP-NOW

static void initEspNow() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_channel(NNV_ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_now_init() != ESP_OK) {
    Serial.println("[ESPNOW] init failed");
    return;
  }
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BROADCAST_MAC, 6);
  peer.channel = NNV_ESPNOW_CHANNEL;
  peer.encrypt = false;
  peer.ifidx = WIFI_IF_STA;
  espNowOk = esp_now_add_peer(&peer) == ESP_OK;
  Serial.printf("[ESPNOW] broadcast peer %s (channel %d)\n", espNowOk ? "ready" : "FAILED", NNV_ESPNOW_CHANNEL);
}

static void broadcast(PacketType type) {
  AlertPacket p = {};
  double lat, lon;
  p.type = type;
  p.trigger = activeTrigger;
  p.gpsSource = currentLocation(lat, lon);
  p.deviceId = deviceId;
  p.alertId = alertId;
  p.seq = txSeq++;
  p.lat = lat;
  p.lon = lon;
  p.uptimeMs = millis();
  nnvSeal(p);

  bool ok = espNowOk && esp_now_send(BROADCAST_MAC, reinterpret_cast<uint8_t *>(&p), sizeof(p)) == ESP_OK;
  ok ? txOk++ : txFail++;
  Serial.printf("[ESPNOW] %s alert#%u seq=%u %s gps=%s %.6f,%.6f -> %s\n", type == PKT_ALERT ? "ALERT" : "CANCEL",
                p.alertId, p.seq, nnvTriggerName(p.trigger), nnvGpsName(p.gpsSource), lat, lon, ok ? "sent" : "FAILED");
}

// ---------------------------------------------------------------- SMS

static void trySendAlertSms() {
  double lat, lon;
  GpsSource src = currentLocation(lat, lon);
  char msg[200];
  if (src == GPS_NONE) {
    snprintf(msg, sizeof(msg), "NNV ALERT! Wearable #%04X detected distress (%s). No GPS fix yet - nearby poles alerted.",
             (unsigned)(deviceId & 0xFFFF), nnvTriggerName(activeTrigger));
  } else {
    snprintf(msg, sizeof(msg), "NNV ALERT! Wearable #%04X detected distress (%s). Location (%s): https://maps.google.com/?q=%.6f,%.6f",
             (unsigned)(deviceId & 0xFFFF), nnvTriggerName(activeTrigger), nnvGpsName(src), lat, lon);
  }
  smsAttempts++;
  lastSmsAttemptMs = millis();
  Serial.printf("[SMS] attempt %u/%u to %s\n", smsAttempts, SMS_MAX_ATTEMPTS, GUARDIAN_NUMBER);
  smsDelivered = nnvSendSms(gsmSerial, GUARDIAN_NUMBER, msg);
  Serial.printf("[SMS] %s\n", smsDelivered ? "delivered to network" : "FAILED - will retry");
}

// ---------------------------------------------------------------- state machine

static void enterState(State s) {
  state = s;
  stateSince = millis();
}

static void startCountdown(uint8_t trigger) {
  if (state != ST_IDLE) return;
  activeTrigger = trigger;
  enterState(ST_COUNTDOWN);
  Serial.printf("[DETECT] distress pattern: %s -> %u s countdown (press button to cancel)\n", nnvTriggerName(trigger),
                COUNTDOWN_MS / 1000);
}

static void startAlert(uint8_t trigger) {
  activeTrigger = trigger;
  alertId++;
  txSeq = 0;
  smsAttempts = 0;
  smsDelivered = false;
  lastBroadcastMs = 0;
  enterState(ST_ALERT);
  beep(2500, 300);
  Serial.printf("[ALERT] *** EMERGENCY #%u ACTIVE (trigger %s) ***\n", alertId, nnvTriggerName(trigger));
}

static void cancelCountdown() {
  Serial.printf("[DETECT] %s countdown cancelled by wearer (false trigger)\n", nnvTriggerName(activeTrigger));
  activeTrigger = TRIG_NONE;
  enterState(ST_IDLE);
  beep(800, 150);
}

static void cancelAlert() {
  if (state != ST_ALERT) return;
  for (int i = 0; i < CANCEL_REPEATS; i++) broadcast(PKT_CANCEL);
  if (smsDelivered) {
    char msg[100];
    snprintf(msg, sizeof(msg), "NNV: wearable #%04X alert cancelled by wearer.", (unsigned)(deviceId & 0xFFFF));
    nnvSendSms(gsmSerial, GUARDIAN_NUMBER, msg);
  }
  Serial.printf("[ALERT] emergency #%u cancelled by wearer\n", alertId);
  activeTrigger = TRIG_NONE;
  enterState(ST_IDLE);
  beep(800, 400);
}

// ---------------------------------------------------------------- distress detection

static uint32_t impactTimes[STOMP_COUNT];
static uint8_t impactIdx;
static bool aboveImpact;
static uint32_t lastImpactMs, freefallStart, fallArmedUntil;

static void resetImpacts() {
  memset(impactTimes, 0, sizeof(impactTimes));
  impactIdx = 0;
}

static uint8_t detectDistress(float g, uint32_t now) {
  // Free fall arms the fall detector for a short window
  if (g < FREEFALL_G) {
    if (!freefallStart) freefallStart = now;
    else if (now - freefallStart >= FREEFALL_MIN_MS) fallArmedUntil = now + FALL_IMPACT_WINDOW_MS;
  } else {
    freefallStart = 0;
  }

  // Rising edge above IMPACT_G with hysteresis and debounce
  bool impact = false;
  if (g > IMPACT_G) {
    if (!aboveImpact) {
      aboveImpact = true;
      if (now - lastImpactMs > IMPACT_DEBOUNCE_MS) {
        impact = true;
        lastImpactMs = now;
      }
    }
  } else if (g < IMPACT_RELEASE_G) {
    aboveImpact = false;
  }
  if (!impact) return TRIG_NONE;

  if (fallArmedUntil && now <= fallArmedUntil) {
    fallArmedUntil = 0;
    resetImpacts();
    return TRIG_FALL;
  }

  impactTimes[impactIdx] = now;
  impactIdx = (impactIdx + 1) % STOMP_COUNT;
  uint32_t oldest = impactTimes[impactIdx];  // slot about to be overwritten = oldest of the last N
  Serial.printf("[DETECT] impact %.2f g\n", g);
  if (oldest && now - oldest <= STOMP_WINDOW_MS) {
    resetImpacts();
    return TRIG_STOMP;
  }
  return TRIG_NONE;
}

static void sampleImu(uint32_t now) {
  if (!imuOk) return;
  sensors_event_t a, gyro, temp;
  imu.getEvent(&a, &gyro, &temp);
  gNow = sqrtf(a.acceleration.x * a.acceleration.x + a.acceleration.y * a.acceleration.y +
               a.acceleration.z * a.acceleration.z) / SENSORS_GRAVITY_STANDARD;
  uint8_t trig = detectDistress(gNow, now);
  if (trig != TRIG_NONE) startCountdown(trig);
}

// ---------------------------------------------------------------- button

static bool btnDown, btnHandled;
static uint32_t btnDownSince;

static void pollButton(uint32_t now) {
  bool down = digitalRead(PIN_BUTTON) == LOW;
  if (down && !btnDown) {
    btnDown = true;
    btnDownSince = now;
    btnHandled = false;
    if (state == ST_COUNTDOWN) {
      cancelCountdown();
      btnHandled = true;
    }
  } else if (!down && btnDown) {
    btnDown = false;
  }
  if (!btnDown || btnHandled) return;

  uint32_t held = now - btnDownSince;
  if (state == ST_IDLE && held >= PANIC_HOLD_MS) {
    btnHandled = true;
    startAlert(TRIG_BUTTON);  // deliberate press: no countdown
  } else if (state == ST_ALERT && held >= CANCEL_HOLD_MS) {
    btnHandled = true;
    cancelAlert();
  }
}

// ---------------------------------------------------------------- serial commands (testing)

static void handleCommand(String cmd) {
  cmd.trim();
  cmd.toLowerCase();
  if (cmd == "panic") {
    if (state != ST_ALERT) startAlert(TRIG_BUTTON);
  } else if (cmd == "stomp") {
    startCountdown(TRIG_STOMP);
  } else if (cmd == "fall") {
    startCountdown(TRIG_FALL);
  } else if (cmd == "cancel") {
    if (state == ST_COUNTDOWN) cancelCountdown();
    else cancelAlert();
  } else if (cmd.startsWith("gps ")) {
    double lat, lon;
    if (sscanf(cmd.c_str() + 4, "%lf %lf", &lat, &lon) == 2) {
      simLat = lat;
      simLon = lon;
      Serial.printf("[GPS] simulated position set to %.6f,%.6f\n", lat, lon);
    } else {
      Serial.println("usage: gps <lat> <lon>");
    }
  } else if (cmd == "status") {
    double lat, lon;
    GpsSource src = currentLocation(lat, lon);
    const char *names[] = {"IDLE", "COUNTDOWN", "ALERT"};
    Serial.printf("state=%s trigger=%s |a|=%.2fg gps=%s %.6f,%.6f sats=%u espnow=%s tx=%lu fail=%lu sms=%s(%u)\n",
                  names[state], nnvTriggerName(activeTrigger), gNow, nnvGpsName(src), lat, lon,
                  gps.satellites.isValid() ? (unsigned)gps.satellites.value() : 0u, espNowOk ? "ok" : "down",
                  (unsigned long)txOk, (unsigned long)txFail, smsDelivered ? "sent" : "pending", smsAttempts);
  } else if (cmd.length()) {
    Serial.println("commands: panic | stomp | fall | cancel | gps <lat> <lon> | status");
  }
}

static void pollSerial() {
  static String line;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      handleCommand(line);
      line = "";
    } else if (line.length() < 64) {
      line += c;
    }
  }
}

// ---------------------------------------------------------------- display

static void drawOled(uint32_t now) {
  if (!oledOk) return;
  double lat, lon;
  GpsSource src = currentLocation(lat, lon);
  oled.clearDisplay();
  oled.setTextSize(1);
  oled.setTextColor(SSD1306_WHITE);
  oled.setCursor(0, 0);
  oled.printf("NNV SHOE    #%04X\n", (unsigned)(deviceId & 0xFFFF));
  switch (state) {
    case ST_IDLE:
      oled.println("Monitoring...");
      oled.printf("|a| = %.2f g\n", gNow);
      break;
    case ST_COUNTDOWN: {
      uint32_t left = (COUNTDOWN_MS - (now - stateSince) + 999) / 1000;
      oled.printf("DISTRESS: %s\n", nnvTriggerName(activeTrigger));
      oled.printf("Alert in %lus\n", (unsigned long)left);
      oled.println("Press btn = cancel");
      break;
    }
    case ST_ALERT:
      oled.setTextSize(2);
      oled.println("! ALERT !");
      oled.setTextSize(1);
      oled.printf("%s  TX:%lu\n", nnvTriggerName(activeTrigger), (unsigned long)txOk);
      oled.printf("SMS: %s (%u)\n", smsDelivered ? "SENT" : "trying", smsAttempts);
      break;
  }
  oled.setCursor(0, 48);
  oled.printf("GPS:%s\n", nnvGpsName(src));
  if (src != GPS_NONE) oled.printf("%.5f,%.5f", lat, lon);
  oled.display();
}

// ---------------------------------------------------------------- setup / loop

void setup() {
  Serial.begin(115200);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  gpsSerial.begin(GPS_BAUD, SERIAL_8N1, PIN_GPS_RX, PIN_GPS_TX);
  gsmSerial.begin(GSM_BAUD, SERIAL_8N1, PIN_GSM_RX, PIN_GSM_TX);
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);

  deviceId = (uint32_t)ESP.getEfuseMac();
  Serial.printf("\n=== NNV Node 1 (shoe wearable) #%04X %s ===\n", (unsigned)(deviceId & 0xFFFF),
                NNV_SIMULATION ? "[SIMULATION]" : "");

  imuOk = imu.begin();
  if (imuOk) {
    imu.setAccelerometerRange(MPU6050_RANGE_8_G);
    imu.setFilterBandwidth(MPU6050_BAND_21_HZ);
  }
  Serial.printf("[IMU] MPU6050 %s\n", imuOk ? "ok" : "NOT FOUND");

  oledOk = oled.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  Serial.printf("[OLED] %s\n", oledOk ? "ok" : "NOT FOUND");

  initEspNow();
  Serial.printf("[CFG] impact>%.1fg x%d in %dms = STOMP, freefall<%.1fg then impact = FALL, hold %dms = PANIC\n",
                IMPACT_G, STOMP_COUNT, STOMP_WINDOW_MS, FREEFALL_G, PANIC_HOLD_MS);
  Serial.println("Type 'help' for test commands.");
  stateSince = millis();
}

void loop() {
  static uint32_t lastSample, lastDraw;
  uint32_t now = millis();

  pollSerial();
  pollGps();

  if (now - lastSample >= SAMPLE_PERIOD_MS) {
    lastSample = now;
    sampleImu(now);
    pollButton(now);
  }

  if (state == ST_COUNTDOWN) {
    uint32_t elapsed = now - stateSince;
    static uint32_t lastBeepSec = UINT32_MAX;
    if (elapsed / 1000 != lastBeepSec) {
      lastBeepSec = elapsed / 1000;
      beep(1800, 120);
    }
    if (elapsed >= COUNTDOWN_MS) {
      lastBeepSec = UINT32_MAX;
      startAlert(activeTrigger);
    }
  }

  if (state == ST_ALERT) {
    // Path 1: ESP-NOW broadcast to street poles, repeated so a pole coming into range still hears it
    if (lastBroadcastMs == 0 || now - lastBroadcastMs >= BROADCAST_INTERVAL_MS) {
      lastBroadcastMs = now;
      broadcast(PKT_ALERT);
    }
    // Path 2: SMS to guardian with retries
    if (!smsDelivered && smsAttempts < SMS_MAX_ATTEMPTS && (smsAttempts == 0 || now - lastSmsAttemptMs >= SMS_RETRY_MS)) {
      trySendAlertSms();
    }
  }

  updateLed(now);
  if (now - lastDraw >= 200) {
    lastDraw = now;
    drawOled(now);
  }
}
