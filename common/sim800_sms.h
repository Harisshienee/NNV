#pragma once
// Minimal SIM800L SMS driver shared by both nodes.
// With NNV_SIMULATION=1 (Wokwi has no GSM modem part) the AT transcript is printed
// to the serial monitor instead of being sent to the modem.

#include <Arduino.h>

#ifndef NNV_SIMULATION
#define NNV_SIMULATION 0
#endif

#if NNV_SIMULATION

inline bool nnvSendSms(HardwareSerial &, const char *number, const String &text) {
  static uint16_t ref = 0;
  Serial.println("[GSM-SIM] > AT                 < OK");
  Serial.println("[GSM-SIM] > AT+CMGF=1          < OK");
  Serial.printf("[GSM-SIM] > AT+CMGS=\"%s\"   < >\n", number);
  Serial.printf("[GSM-SIM] > %s<Ctrl-Z>\n", text.c_str());
  Serial.printf("[GSM-SIM] < +CMGS: %u  OK  (SMS delivered to modem)\n", ++ref);
  return true;
}

#else

inline bool nnvGsmExpect(HardwareSerial &modem, const char *token, uint32_t timeoutMs) {
  String buf;
  uint32_t start = millis();
  while (millis() - start < timeoutMs) {
    while (modem.available()) {
      buf += (char)modem.read();
      if (buf.indexOf(token) >= 0) return true;
      if (buf.indexOf("ERROR") >= 0) return false;
    }
    delay(5);
  }
  return false;
}

inline bool nnvGsmCommand(HardwareSerial &modem, const char *cmd, const char *expect, uint32_t timeoutMs) {
  while (modem.available()) modem.read();
  modem.print(cmd);
  modem.print('\r');
  return nnvGsmExpect(modem, expect, timeoutMs);
}

inline bool nnvSendSms(HardwareSerial &modem, const char *number, const String &text) {
  if (!nnvGsmCommand(modem, "AT", "OK", 1000)) return false;
  if (!nnvGsmCommand(modem, "AT+CMGF=1", "OK", 1000)) return false;
  modem.printf("AT+CMGS=\"%s\"\r", number);
  if (!nnvGsmExpect(modem, ">", 5000)) return false;
  modem.print(text);
  modem.write(26);  // Ctrl-Z sends the message
  return nnvGsmExpect(modem, "+CMGS", 15000);
}

#endif
