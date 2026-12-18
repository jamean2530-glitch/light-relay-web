/*
 * โปรเจกต์: ระบบเปิด-ปิดไฟอัตโนมัติตามแสง 2 ระบบ (NodeMCU ESP8266 + Supabase + GitHub Pages)
 *
 * การต่อสาย (ตามรูปวงจร):
 * - LDR Sensor: VCC -> 3V3, GND -> GND, AO -> A0
 * - Relay 1 Ch: VCC -> VIN (5V), GND -> GND, IN -> D1 (GPIO5)
 * - หลอดไฟ + แบตเตอรี่: แบต (+) -> COM, NO -> หลอดไฟ (+), แบต (-) -> หลอดไฟ (-)
 */

#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClientSecureBearSSL.h>

// ================= 1. ตั้งค่า Wi-Fi (ต้องเป็น 2.4GHz) =================
const char* WIFI_SSID = "ชื่อ_WiFi_ของคุณ";
const char* WIFI_PASS = "รหัสผ่าน_WiFi";

// ================= 2. ตั้งค่า Supabase (จาก Project Settings -> API) =================
const String SUPABASE_URL = "https://ipmkmgxryinwcbmjowqz.supabase.co"; // ไม่ต้องใส่ / ปิดท้าย
const String SUPABASE_KEY = "sb_publishable_gSwWwb9IVfyp1VhdEpyKVQ_lwpVGxmu";

// ================= 3. ตั้งค่าขาและโมดูล =================
const int LDR_PIN   = A0;
const int RELAY_PIN = D1;

const bool RELAY_ACTIVE_LOW = true;  // Relay ทั่วไปเปิดเมื่อส่ง LOW (ถ้าสลับด้านให้แก้เป็น false)
const bool LDR_INVERT       = true;  // มืดแล้ว % ลดลง (ถ้ากลับด้านให้แก้เป็น false)

// ================= ตัวแปรระบบ =================
String controlMode     = "auto";
bool manualRelayState  = false;
bool currentRelayState = false;
int lightThreshold     = 40;
int currentLightPct    = 0;

unsigned long lastSyncMs = 0;
unsigned long lastLogMs  = 0;
const unsigned long SYNC_INTERVAL_MS = 1500; // ดึงคำสั่ง + อัปเดตค่าปัจจุบันทุก 1.5 วินาที
const unsigned long LOG_INTERVAL_MS  = 5000; // บันทึกจุดกราฟลง Supabase ทุก 5 วินาที

void applyRelay(bool turnOn) {
  currentRelayState = turnOn;
  if (RELAY_ACTIVE_LOW) {
    digitalWrite(RELAY_PIN, turnOn ? LOW : HIGH);
  } else {
    digitalWrite(RELAY_PIN, turnOn ? HIGH : LOW);
  }
}

int readLightPercent() {
  int raw = analogRead(LDR_PIN);
  int pct = LDR_INVERT ? map(raw, 0, 1023, 100, 0) : map(raw, 0, 1023, 0, 100);
  return constrain(pct, 0, 100);
}

void fetchControlState() {
  std::unique_ptr<BearSSL::WiFiClientSecure> client(new BearSSL::WiFiClientSecure);
  client->setInsecure();

  HTTPClient https;
  String endpoint = SUPABASE_URL + "/rest/v1/device_state?id=eq.1&select=mode,manual_relay,threshold";

  if (https.begin(*client, endpoint)) {
    https.addHeader("apikey", SUPABASE_KEY);
    if (SUPABASE_KEY.startsWith("eyJ")) {
      https.addHeader("Authorization", "Bearer " + SUPABASE_KEY);
    }

    int code = https.GET();
    if (code == HTTP_CODE_OK) {
      String payload = https.getString();
      if (payload.indexOf("\"manual\"") >= 0) {
        controlMode = "manual";
      } else if (payload.indexOf("\"auto\"") >= 0) {
        controlMode = "auto";
      }

      if (payload.indexOf("\"manual_relay\":true") >= 0) {
        manualRelayState = true;
      } else if (payload.indexOf("\"manual_relay\":false") >= 0) {
        manualRelayState = false;
      }

      int thIdx = payload.indexOf("\"threshold\":");
      if (thIdx >= 0) {
        int val = payload.substring(thIdx + 12).toInt();
        if (val >= 5 && val <= 95) {
          lightThreshold = val;
        }
      }
    } else {
      Serial.printf("[GET device_state] HTTP %d\n", code);
    }
    https.end();
  }
}

void updateDeviceState() {
  std::unique_ptr<BearSSL::WiFiClientSecure> client(new BearSSL::WiFiClientSecure);
  client->setInsecure();

  HTTPClient https;
  String endpoint = SUPABASE_URL + "/rest/v1/device_state?id=eq.1";

  if (https.begin(*client, endpoint)) {
    https.addHeader("apikey", SUPABASE_KEY);
    if (SUPABASE_KEY.startsWith("eyJ")) {
      https.addHeader("Authorization", "Bearer " + SUPABASE_KEY);
    }
    https.addHeader("Content-Type", "application/json");
    https.addHeader("Prefer", "return=minimal");

    String body = "{\"current_light\":" + String(currentLightPct) +
                  ",\"relay_on\":" + String(currentRelayState ? "true" : "false") + "}";
    int code = https.PATCH(body);
    if (code < 200 || code >= 300) {
      Serial.printf("[PATCH device_state] HTTP %d\n", code);
    }
    https.end();
  }
}

void insertLightLog() {
  std::unique_ptr<BearSSL::WiFiClientSecure> client(new BearSSL::WiFiClientSecure);
  client->setInsecure();

  HTTPClient https;
  String endpoint = SUPABASE_URL + "/rest/v1/light_logs";

  if (https.begin(*client, endpoint)) {
    https.addHeader("apikey", SUPABASE_KEY);
    if (SUPABASE_KEY.startsWith("eyJ")) {
      https.addHeader("Authorization", "Bearer " + SUPABASE_KEY);
    }
    https.addHeader("Content-Type", "application/json");
    https.addHeader("Prefer", "return=minimal");

    String body = "{\"light\":" + String(currentLightPct) +
                  ",\"relay_on\":" + String(currentRelayState ? "true" : "false") +
                  ",\"mode\":\"" + controlMode + "\"}";
    int code = https.POST(body);
    if (code < 200 || code >= 300) {
      Serial.printf("[POST light_logs] HTTP %d\n", code);
    }
    https.end();
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(RELAY_PIN, OUTPUT);
  applyRelay(false);

  WiFi.mode(WIFI_STA);
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  Serial.print("Connecting to WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nWiFi Connected! IP: " + WiFi.localIP().toString());
}

void loop() {
  currentLightPct = readLightPercent();

  // ควบคุม Relay ตามโหมดล่าสุดทันที
  if (controlMode == "auto") {
    applyRelay(currentLightPct < lightThreshold);
  } else {
    applyRelay(manualRelayState);
  }

  unsigned long now = millis();
  if (WiFi.status() == WL_CONNECTED) {
    if (now - lastSyncMs >= SYNC_INTERVAL_MS) {
      lastSyncMs = now;
      fetchControlState();

      // อัปเดตผลลัพธ์หลังรับคำสั่งใหม่แล้วส่งกลับ Supabase
      if (controlMode == "auto") {
        applyRelay(currentLightPct < lightThreshold);
      } else {
        applyRelay(manualRelayState);
      }
      updateDeviceState();

      Serial.printf("Light: %d%% | Mode: %s | Relay: %s | Threshold: %d%%\n",
                    currentLightPct, controlMode.c_str(),
                    currentRelayState ? "ON" : "OFF", lightThreshold);
    }

    if (now - lastLogMs >= LOG_INTERVAL_MS) {
      lastLogMs = now;
      insertLightLog();
    }
  }
  delay(50);
}
