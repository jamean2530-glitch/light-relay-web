/*
 * โปรเจกต์: ระบบเปิด-ปิดไฟอัตโนมัติตามแสง + เว็บไซต์ GUI 2 ระบบ (Auto / Manual) พร้อมกราฟ Real-time
 * บอร์ด: NodeMCU ESP8266 (ESP-12E)
 *
 * การต่อสาย (Pinout):
 * - LDR Sensor: VCC -> 3V3, GND -> GND, AO -> A0
 * - Relay 1 Ch: VCC -> VIN (5V), GND -> GND, IN -> D1 (GPIO5)
 */

#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>

// ================= ตั้งค่า Wi-Fi =================
const char* WIFI_SSID = "ชื่อ_WiFi_ของคุณ";
const char* WIFI_PASS = "รหัสผ่าน_WiFi";

// ================= ตั้งค่าขาอุปกรณ์ =================
const int LDR_PIN   = A0;
const int RELAY_PIN = D1;

// โมดูล Relay ทั่วไปมักทำงานแบบ Active LOW (ส่ง LOW = เปิดไฟ, HIGH = ปิดไฟ)
// ถ้าลองแล้วสลับด้านกัน ให้เปลี่ยนค่านี้เป็น false
const bool RELAY_ACTIVE_LOW = true;

// เซนเซอร์ LDR บางรุ่นสว่างมากค่า Analog จะต่ำ (กลับด้าน)
// ถ้าสว่างแล้ว % ลดลง ให้เปลี่ยนค่านี้เป็น false
const bool LDR_INVERT = true;

// ================= ตัวแปรระบบ =================
ESP8266WebServer server(80);

String controlMode = "auto";  // "auto" หรือ "manual"
bool manualRelayState = false;
bool currentRelayState = false;
int lightThreshold = 40;      // เกณฑ์เปิดไฟอัตโนมัติ (< 40% เปิดไฟ)
int currentLightPct = 0;

void applyRelay(bool turnOn) {
  currentRelayState = turnOn;
  if (RELAY_ACTIVE_LOW) {
    digitalWrite(RELAY_PIN, turnOn ? LOW : HIGH);
  } else {
    digitalWrite(RELAY_PIN, turnOn ? HIGH : LOW);
  }
}

int readLightPercent() {
  int raw = analogRead(LDR_PIN); // 0 - 1023
  int pct = LDR_INVERT ? map(raw, 0, 1023, 100, 0) : map(raw, 0, 1023, 0, 100);
  return constrain(pct, 0, 100);
}

// ================= หน้าเว็บไซต์ HTML + CSS + JS (ทำงานแบบ Offline ไม่ต้องใช้เน็ตนอก) =================
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="th">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>ระบบควบคุมไฟ 2 ระบบ - ESP8266</title>
  <style>
    * { box-sizing: border-box; font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif; }
    body { margin: 0; padding: 16px; background: #0f172a; color: #f8fafc; display: flex; justify-content: center; }
    .container { width: 100%; max-width: 640px; display: flex; flex-direction: column; gap: 14px; }
    .header { display: flex; flex-wrap: wrap; justify-content: space-between; align-items: center; gap: 10px; }
    h1 { font-size: 18px; margin: 0; }
    .seg { display: inline-flex; background: #1e293b; border: 1px solid #334155; border-radius: 10px; padding: 3px; }
    .seg button { border: none; background: transparent; color: #94a3b8; padding: 7px 14px; border-radius: 7px; cursor: pointer; font-size: 13px; font-weight: 600; }
    .seg button.active { background: #3b82f6; color: #ffffff; }
    .grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(170px, 1fr)); gap: 12px; }
    .card { background: #1e293b; border: 1px solid #334155; border-radius: 12px; padding: 14px; }
    .label { font-size: 12px; color: #94a3b8; margin-bottom: 4px; }
    .value { font-size: 24px; font-weight: 700; }
    .switch-btn { width: 100%; display: flex; justify-content: space-between; align-items: center; cursor: pointer; text-align: left; color: inherit; }
    .switch-btn.on { border-color: #22c55e; }
    .track { width: 52px; height: 28px; background: #475569; border-radius: 999px; padding: 3px; transition: 0.2s; }
    .switch-btn.on .track { background: #22c55e; }
    .thumb { width: 22px; height: 22px; background: #ffffff; border-radius: 50%; transition: 0.2s; }
    .switch-btn.on .thumb { transform: translateX(24px); }
    .status-on { color: #22c55e; }
    .status-off { color: #94a3b8; }
    svg { width: 100%; height: 180px; display: block; }
  </style>
</head>
<body>
  <div class="container">
    <div class="header">
      <h1>ระบบควบคุมไฟอัตโนมัติ (2 ระบบ)</h1>
      <div class="seg">
        <button id="btnAuto" class="active" onclick="setMode('auto')">1. Auto (ตามแสง)</button>
        <button id="btnManual" onclick="setMode('manual')">2. Manual (คุมเอง)</button>
      </div>
    </div>

    <div class="grid">
      <button id="powerBtn" class="card switch-btn" onclick="togglePower()">
        <div>
          <div class="label">สวิตช์หลอดไฟ (GUI)</div>
          <div id="powerText" class="value status-off" style="font-size:18px;">ปิด (OFF)</div>
        </div>
        <div class="track"><div class="thumb"></div></div>
      </button>

      <div class="card">
        <div class="label">ความสว่างจาก LDR</div>
        <div id="lightVal" class="value">--%</div>
      </div>

      <div class="card">
        <div class="label">เกณฑ์เปิดไฟ Auto</div>
        <div class="value" style="color:#f59e0b;">&lt; <span id="thVal">40</span>%</div>
      </div>
    </div>

    <div class="card">
      <div style="display:flex; justify-content:space-between; font-size:12px; margin-bottom:8px;">
        <span style="font-weight:600;">กราฟความสว่าง Real-time (%)</span>
        <span id="modeBadge" style="color:#94a3b8;">โหมด: Auto</span>
      </div>
      <svg viewBox="0 0 600 170">
        <line x1="40" y1="15" x2="585" y2="15" stroke="#334155" />
        <line x1="40" y1="80" x2="585" y2="80" stroke="#334155" />
        <line x1="40" y1="145" x2="585" y2="145" stroke="#334155" />
        <text x="34" y="19" fill="#94a3b8" font-size="12" text-anchor="end">100</text>
        <text x="34" y="84" fill="#94a3b8" font-size="12" text-anchor="end">50</text>
        <text x="34" y="149" fill="#94a3b8" font-size="12" text-anchor="end">0</text>
        <line id="thLine" x1="40" y1="93" x2="585" y2="93" stroke="#f59e0b" stroke-width="1.5" stroke-dasharray="5,4" />
        <path id="linePath" d="" fill="none" stroke="#38bdf8" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round" />
      </svg>
    </div>
  </div>

  <script>
    const MAX_PTS = 20;
    let pts = [];
    let state = { light: 0, threshold: 40, mode: 'auto', relay: false };

    function render() {
      document.getElementById('lightVal').textContent = state.light + '%';
      document.getElementById('thVal').textContent = state.threshold;
      document.getElementById('btnAuto').className = state.mode === 'auto' ? 'active' : '';
      document.getElementById('btnManual').className = state.mode === 'manual' ? 'active' : '';
      document.getElementById('modeBadge').textContent = state.mode === 'auto' ? 'โหมด: Auto (ตามแสง)' : 'โหมด: Manual (คุมเอง)';

      const pb = document.getElementById('powerBtn');
      const pt = document.getElementById('powerText');
      if (state.relay) {
        pb.classList.add('on');
        pt.textContent = 'เปิด (ON)';
        pt.className = 'value status-on';
      } else {
        pb.classList.remove('on');
        pt.textContent = 'ปิด (OFF)';
        pt.className = 'value status-off';
      }
      pt.style.fontSize = '18px';

      const thY = 145 - (state.threshold / 100) * 130;
      const thLine = document.getElementById('thLine');
      thLine.setAttribute('y1', thY);
      thLine.setAttribute('y2', thY);

      if (pts.length > 1) {
        const step = 540 / (MAX_PTS - 1);
        const d = pts.map((v, i) => {
          const x = 45 + i * step;
          const y = 145 - (v / 100) * 130;
          return (i === 0 ? 'M ' : 'L ') + x.toFixed(1) + ' ' + y.toFixed(1);
        }).join(' ');
        document.getElementById('linePath').setAttribute('d', d);
      }
    }

    async function fetchStatus() {
      try {
        const res = await fetch('/status');
        state = await res.json();
        pts.push(state.light);
        if (pts.length > MAX_PTS) pts.shift();
        render();
      } catch (e) {}
    }

    async function setMode(m) {
      await fetch('/set?mode=' + m);
      fetchStatus();
    }

    async function togglePower() {
      const next = state.relay ? 0 : 1;
      await fetch('/set?mode=manual&relay=' + next);
      fetchStatus();
    }

    fetchStatus();
    setInterval(fetchStatus, 1000);
  </script>
</body>
</html>
)rawliteral";

void handleRoot() {
  server.send_P(200, "text/html", INDEX_HTML);
}

void handleStatus() {
  String json = "{";
  json += "\"light\":" + String(currentLightPct) + ",";
  json += "\"threshold\":" + String(lightThreshold) + ",";
  json += "\"mode\":\"" + controlMode + "\",";
  json += "\"relay\":" + String(currentRelayState ? "true" : "false");
  json += "}";
  server.send(200, "application/json", json);
}

void handleSet() {
  if (server.hasArg("mode")) {
    String m = server.arg("mode");
    if (m == "auto" || m == "manual") {
      controlMode = m;
    }
  }
  if (server.hasArg("relay")) {
    manualRelayState = (server.arg("relay") == "1");
    controlMode = "manual";
  }
  if (server.hasArg("th")) {
    lightThreshold = constrain(server.arg("th").toInt(), 5, 95);
  }
  server.send(200, "text/plain", "OK");
}

void setup() {
  Serial.begin(115200);
  pinMode(RELAY_PIN, OUTPUT);
  applyRelay(false);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("Connecting to WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nConnected! Open browser at: http://" + WiFi.localIP().toString());

  server.on("/", handleRoot);
  server.on("/status", handleStatus);
  server.on("/set", handleSet);
  server.begin();
}

void loop() {
  server.handleClient();
  currentLightPct = readLightPercent();

  if (controlMode == "auto") {
    applyRelay(currentLightPct < lightThreshold);
  } else {
    applyRelay(manualRelayState);
  }
  delay(50);
}
