// NNV Node 2 - street-pole unit.
// Listens for ESP-NOW emergency packets from shoe wearables (Node 1). On a new alert it sounds
// a two-tone siren with strobes to deter the attacker and draw nearby people, and independently
// sends a backup SMS with the pole location and the wearer's GPS link.

#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Arduino.h>
#include <WiFi.h>
#include <Wire.h>
#include <esp_now.h>
#include <esp_wifi.h>

#include "alert_packet.h"
#include "config.h"
#include "sim800_sms.h"

static Adafruit_SSD1306 oled(128, 64, &Wire, -1);
static HardwareSerial &gsmSerial = Serial1;
static bool oledOk, espNowOk;

// ---------------------------------------------------------------- receive queue (callback -> loop)

struct RxItem {
  uint8_t mac[6];
  uint8_t data[sizeof(AlertPacket)];
  int len;
};

static const uint8_t RX_QUEUE_LEN = 8;
static RxItem rxQueue[RX_QUEUE_LEN];
static volatile uint8_t rxHead, rxTail;
static volatile uint32_t rxDropped;
static portMUX_TYPE rxMux = portMUX_INITIALIZER_UNLOCKED;

static void queuePacket(const uint8_t *mac, const uint8_t *data, int len) {
  portENTER_CRITICAL(&rxMux);
  uint8_t next = (rxHead + 1) % RX_QUEUE_LEN;
  if (next == rxTail || len <= 0) {
    rxDropped++;
  } else {
    RxItem &item = rxQueue[rxHead];
    memcpy(item.mac, mac, 6);
    item.len = len;
    memcpy(item.data, data, min(len, (int)sizeof(AlertPacket)));
    rxHead = next;
  }
  portEXIT_CRITICAL(&rxMux);
}

// Runs in the Wi-Fi task: copy only, no processing.
static void onEspNowRecv(const uint8_t *mac, const uint8_t *data, int len) { queuePacket(mac, data, len); }

static bool dequeuePacket(RxItem &out) {
  bool have = false;
  portENTER_CRITICAL(&rxMux);
  if (rxTail != rxHead) {
    out = rxQueue[rxTail];
    rxTail = (rxTail + 1) % RX_QUEUE_LEN;
    have = true;
  }
  portEXIT_CRITICAL(&rxMux);
  return have;
}

// ---------------------------------------------------------------- alert state

static struct {
  bool active;
  bool silenced;
  AlertPacket last;
  uint32_t firstMs, lastPacketMs;
  uint32_t packets;
  uint8_t smsAttempts;
  bool smsDelivered;
  uint32_t lastSmsAttemptMs;
} alert;

struct SeenAlert {
  uint32_t deviceId;
  uint16_t alertId;
  bool cancelled;
};
static SeenAlert seen[SEEN_ALERTS];
static uint8_t seenIdx;
static uint32_t rxValid, rxInvalid;
static uint16_t testAlertId;

static SeenAlert *findSeen(uint32_t deviceId, uint16_t alertId) {
  for (auto &s : seen)
    if (s.deviceId == deviceId && s.alertId == alertId) return &s;
  return nullptr;
}

static void rememberSeen(uint32_t deviceId, uint16_t alertId) {
  seen[seenIdx] = {deviceId, alertId, false};
  seenIdx = (seenIdx + 1) % SEEN_ALERTS;
}

static bool sameAlert(const AlertPacket &p) {
  return alert.active && alert.last.deviceId == p.deviceId && alert.last.alertId == p.alertId;
}

static void stopSiren() {
  noTone(PIN_SIREN);
  digitalWrite(PIN_STROBE_A, LOW);
  digitalWrite(PIN_STROBE_B, LOW);
}

static void sendBackupSms(bool cancelled) {
  const AlertPacket &p = alert.last;
  char msg[200];
  if (cancelled) {
    snprintf(msg, sizeof(msg), "NNV %s: wearable #%04X alert cancelled by wearer.", POLE_ID,
             (unsigned)(p.deviceId & 0xFFFF));
  } else if (p.gpsSource == GPS_NONE) {
    snprintf(msg, sizeof(msg), "NNV %s BACKUP: wearable #%04X distress (%s) near pole: https://maps.google.com/?q=%.6f,%.6f",
             POLE_ID, (unsigned)(p.deviceId & 0xFFFF), nnvTriggerName(p.trigger), POLE_LAT, POLE_LON);
  } else {
    snprintf(msg, sizeof(msg), "NNV %s BACKUP: wearable #%04X distress (%s) at pole %.5f,%.5f. Wearer GPS(%s): https://maps.google.com/?q=%.6f,%.6f",
             POLE_ID, (unsigned)(p.deviceId & 0xFFFF), nnvTriggerName(p.trigger), POLE_LAT, POLE_LON,
             nnvGpsName(p.gpsSource), p.lat, p.lon);
  }
  if (!cancelled) {
    alert.smsAttempts++;
    alert.lastSmsAttemptMs = millis();
    Serial.printf("[SMS] backup attempt %u/%u to %s\n", alert.smsAttempts, SMS_MAX_ATTEMPTS, BACKUP_NUMBER);
  }
  bool ok = nnvSendSms(gsmSerial, BACKUP_NUMBER, msg);
  if (!cancelled) alert.smsDelivered = ok;
  Serial.printf("[SMS] %s\n", ok ? "delivered to network" : "FAILED");
}

static void handlePacket(const AlertPacket &p, const uint8_t *mac) {
  uint32_t now = millis();
  Serial.printf("[ESPNOW] %s from %02X:%02X:%02X:%02X:%02X:%02X dev#%04X alert#%u seq=%u %s gps=%s %.6f,%.6f\n",
                p.type == PKT_ALERT ? "ALERT" : "CANCEL", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                (unsigned)(p.deviceId & 0xFFFF), p.alertId, p.seq, nnvTriggerName(p.trigger), nnvGpsName(p.gpsSource),
                p.lat, p.lon);

  if (p.type == PKT_CANCEL) {
    if (SeenAlert *s = findSeen(p.deviceId, p.alertId)) s->cancelled = true;
    if (sameAlert(p)) {
      Serial.println("[ALERT] cancelled by wearer -> siren off");
      bool notify = alert.smsDelivered;
      alert.last = p;
      alert.active = false;
      stopSiren();
      if (notify) sendBackupSms(true);
    }
    return;
  }

  if (sameAlert(p)) {
    alert.last = p;  // newer position
    alert.lastPacketMs = now;
    alert.packets++;
    return;
  }
  SeenAlert *s = findSeen(p.deviceId, p.alertId);
  if (s && s->cancelled) return;  // late rebroadcast of a cancelled alert

  alert = {};
  alert.active = true;
  alert.last = p;
  alert.firstMs = alert.lastPacketMs = now;
  alert.packets = 1;
  if (s) {
    // Same emergency back in range after the siren timed out: siren again, backup SMS already handled
    alert.smsDelivered = true;
    Serial.printf("[ALERT] wearable #%04X back in range -> SIREN ON\n", (unsigned)(p.deviceId & 0xFFFF));
  } else {
    rememberSeen(p.deviceId, p.alertId);
    Serial.printf("[ALERT] *** NEW EMERGENCY from wearable #%04X (%s) -> SIREN ON + backup SMS ***\n",
                  (unsigned)(p.deviceId & 0xFFFF), nnvTriggerName(p.trigger));
  }
}

static void processQueue() {
  RxItem item;
  while (dequeuePacket(item)) {
    AlertPacket p;
    if (nnvValidate(item.data, item.len, p)) {
      rxValid++;
      handlePacket(p, item.mac);
    } else {
      rxInvalid++;
      Serial.printf("[ESPNOW] ignored invalid packet (%d bytes)\n", item.len);
    }
  }
}

// Builds a packet like Node 1 would and pushes it through the real receive path.
static void injectPacket(PacketType type, uint8_t trigger) {
  static const uint8_t fakeMac[6] = {0x24, 0x0A, 0xC4, 0x5E, 0xED, 0x01};
  if (type == PKT_ALERT) testAlertId++;
  AlertPacket p = {};
  p.type = type;
  p.trigger = trigger;
  p.gpsSource = GPS_SIMULATED;
  p.deviceId = 0x5EED0001;
  p.alertId = testAlertId;
  p.lat = POLE_LAT - 0.0004;
  p.lon = POLE_LON + 0.0003;
  p.uptimeMs = millis();
  nnvSeal(p);
  Serial.printf("[TEST] injecting simulated %s packet\n", type == PKT_ALERT ? "ALERT" : "CANCEL");
  queuePacket(fakeMac, reinterpret_cast<const uint8_t *>(&p), sizeof(p));
}

static void silence() {
  if (!alert.active) return;
  alert.silenced = true;
  stopSiren();
  Serial.println("[ALERT] siren silenced at pole (backup SMS unaffected)");
}

// ---------------------------------------------------------------- outputs

static void updateSiren(uint32_t now) {
  if (alert.active && now - alert.lastPacketMs > SIREN_HOLD_MS) {
    Serial.printf("[ALERT] no packets for %d s -> siren off\n", SIREN_HOLD_MS / 1000);
    alert.active = false;
    stopSiren();
  }
  if (!alert.active || alert.silenced) return;

  static uint32_t lastStep;
  static bool high;
  if (now - lastStep >= SIREN_STEP_MS) {
    lastStep = now;
    high = !high;
    tone(PIN_SIREN, high ? SIREN_HIGH_HZ : SIREN_LOW_HZ);
    digitalWrite(PIN_STROBE_A, high);
    digitalWrite(PIN_STROBE_B, !high);
  }
}

static void updateListenLed(uint32_t now) {
  bool on = espNowOk ? (now % 2000) < 100 : (now / 150) % 2;  // heartbeat, or fast blink if radio is down
  digitalWrite(PIN_LISTEN_LED, on);
}

static void drawOled(uint32_t now) {
  if (!oledOk) return;
  oled.clearDisplay();
  oled.setTextSize(1);
  oled.setTextColor(SSD1306_WHITE);
  oled.setCursor(0, 0);
  oled.printf("NNV %s  %s\n", POLE_ID, espNowOk ? "RF ok" : "RF--");
  if (!alert.active) {
    oled.setTextSize(2);
    oled.println("LISTENING");
    oled.setTextSize(1);
    oled.printf("rx ok:%lu bad:%lu\n", (unsigned long)rxValid, (unsigned long)rxInvalid);
    oled.printf("Pole %.4f,%.4f\n", POLE_LAT, POLE_LON);
  } else {
    const AlertPacket &p = alert.last;
    oled.setTextSize(2);
    oled.println(alert.silenced ? "SILENCED" : "! SIREN !");
    oled.setTextSize(1);
    oled.printf("#%04X %s pk:%lu\n", (unsigned)(p.deviceId & 0xFFFF), nnvTriggerName(p.trigger),
                (unsigned long)alert.packets);
    oled.printf("GPS:%s\n%.5f,%.5f\n", nnvGpsName(p.gpsSource), p.lat, p.lon);
    oled.printf("SMS:%s last:%lus", alert.smsDelivered ? "SENT" : "try",
                (unsigned long)((now - alert.lastPacketMs) / 1000));
  }
  oled.display();
}

// ---------------------------------------------------------------- inputs

static void pollButton(uint32_t now) {
  static bool down, handled;
  static uint32_t downSince;
  bool pressed = digitalRead(PIN_BUTTON) == LOW;
  if (pressed && !down) {
    down = true;
    handled = false;
    downSince = now;
  } else if (!pressed && down) {
    down = false;
    if (!handled && now - downSince > 30) silence();  // short press
  }
  if (down && !handled && now - downSince >= TEST_HOLD_MS) {
    handled = true;
    injectPacket(PKT_ALERT, TRIG_TEST);
  }
}

static void handleCommand(String cmd) {
  cmd.trim();
  cmd.toLowerCase();
  if (cmd == "inject" || cmd == "inject stomp") injectPacket(PKT_ALERT, TRIG_STOMP);
  else if (cmd == "inject fall") injectPacket(PKT_ALERT, TRIG_FALL);
  else if (cmd == "inject button") injectPacket(PKT_ALERT, TRIG_BUTTON);
  else if (cmd == "cancel") injectPacket(PKT_CANCEL, alert.last.trigger);
  else if (cmd == "silence") silence();
  else if (cmd == "status") {
    Serial.printf("espnow=%s alert=%s silenced=%d packets=%lu rx_ok=%lu rx_bad=%lu dropped=%lu sms=%s(%u)\n",
                  espNowOk ? "ok" : "down", alert.active ? "ACTIVE" : "none", alert.silenced,
                  (unsigned long)alert.packets, (unsigned long)rxValid, (unsigned long)rxInvalid,
                  (unsigned long)rxDropped, alert.smsDelivered ? "sent" : "-", alert.smsAttempts);
  } else if (cmd.length()) {
    Serial.println("commands: inject [stomp|fall|button] | cancel | silence | status");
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

// ---------------------------------------------------------------- setup / loop

static void initEspNow() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_channel(NNV_ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  espNowOk = esp_now_init() == ESP_OK && esp_now_register_recv_cb(onEspNowRecv) == ESP_OK;
  Serial.printf("[ESPNOW] receiver %s on channel %d, MAC %s\n", espNowOk ? "listening" : "FAILED", NNV_ESPNOW_CHANNEL,
                WiFi.macAddress().c_str());
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_SIREN, OUTPUT);
  pinMode(PIN_STROBE_A, OUTPUT);
  pinMode(PIN_STROBE_B, OUTPUT);
  pinMode(PIN_LISTEN_LED, OUTPUT);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  gsmSerial.begin(GSM_BAUD, SERIAL_8N1, PIN_GSM_RX, PIN_GSM_TX);
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);

  Serial.printf("\n=== NNV Node 2 (street pole) %s %s ===\n", POLE_ID, NNV_SIMULATION ? "[SIMULATION]" : "");
  oledOk = oled.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  Serial.printf("[OLED] %s\n", oledOk ? "ok" : "NOT FOUND");
  initEspNow();
  Serial.println("Type 'help' for test commands. Hold the button 2 s for a self-test alert.");
}

void loop() {
  static uint32_t lastPoll, lastDraw;
  uint32_t now = millis();

  pollSerial();
  processQueue();

  if (now - lastPoll >= 20) {
    lastPoll = now;
    pollButton(now);
  }

  // Backup alert path: independent SMS from the pole, with retries
  if (alert.active && !alert.smsDelivered && alert.smsAttempts < SMS_MAX_ATTEMPTS &&
      (alert.smsAttempts == 0 || now - alert.lastSmsAttemptMs >= SMS_RETRY_MS)) {
    sendBackupSms(false);
  }

  updateSiren(now);
  updateListenLed(now);
  if (now - lastDraw >= 200) {
    lastDraw = now;
    drawOled(now);
  }
}
