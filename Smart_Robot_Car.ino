// ESP32 Dev Module + L298N: Bluetooth, WiFiManager, mDNS, and Remote Wi-Fi Reset
#include <BluetoothSerial.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiManager.h> // مكتبة WiFiManager بواسطة tzapu
#include <ESPmDNS.h>     // موجودة جاهزة في ESP32
#include <ctype.h>

// بيانات الدخول لصفحة التحكم بالعربية
const char* WEB_USER = "car";
const char* WEB_PASSWORD = "12345678";

// إعدادات الهوت سبوت الخاصة بالإعداد
const char* AP_NAME = "ESP32-Car-Setup";
const char* AP_PASS = "12345678";

const int ENA = 25, IN1 = 26, IN2 = 27;
const int IN3 = 14, IN4 = 12, ENB = 32;

BluetoothSerial BT;
WebServer server(80);
QueueHandle_t wifiQueue;

enum Source { NONE, BT_SOURCE, WIFI_SOURCE };
void applyCommand(char c, Source source);

Source owner = NONE;
unsigned long lastCommand = 0;
int motorA = 0, motorB = 0;
bool shouldResetWifi = false;

void setMotors(int a, int b) {
  digitalWrite(ENA, LOW);
  digitalWrite(ENB, LOW);
  digitalWrite(IN1, a > 0);
  digitalWrite(IN2, a < 0);
  digitalWrite(IN3, b > 0);
  digitalWrite(IN4, b < 0);
  digitalWrite(ENA, a != 0);
  digitalWrite(ENB, b != 0);
  motorA = a;
  motorB = b;
}

void stopCar() {
  setMotors(0, 0);
  owner = NONE;
}

void applyCommand(char c, Source source) {
  c = toupper((unsigned char)c);
  if (c == 'S') {
    stopCar();
    return;
  }
  int a = 0, b = 0;
  if (c == 'F') { a = 1; b = 1; }
  else if (c == 'B') { a = -1; b = -1; }
  else if (c == 'L') { a = -1; b = 1; }
  else if (c == 'R') { a = 1; b = -1; }
  else return;

  if (a != motorA || b != motorB) setMotors(a, b);
  owner = source;
  lastCommand = millis();
}

// تصميم الموقع مع زرار Change Wi-Fi
const char PAGE[] PROGMEM = R"HTML(
<!doctype html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no">
<title>ESP32 Car Remote</title>
<style>
  * { box-sizing: border-box; user-select: none; -webkit-user-select: none; -webkit-touch-callout: none; }
  body {
    margin: 0; font-family: system-ui, -apple-system, sans-serif;
    background: #121212; color: #fff;
    display: flex; flex-direction: column; align-items: center; justify-content: center;
    min-height: 100vh; touch-action: none;
  }
  h2 { margin: 0 0 8px; font-weight: 600; letter-spacing: 0.5px; }
  #status {
    font-size: 14px; color: #9ca3af; margin-bottom: 24px;
    padding: 6px 14px; background: #1f2937; border-radius: 20px;
  }
  .pad {
    display: grid;
    grid-template-columns: repeat(3, 95px);
    grid-template-rows: repeat(3, 95px);
    gap: 14px;
  }
  button {
    border: none; border-radius: 20px; background: #262626; color: #fff;
    font-size: 32px; font-weight: bold; box-shadow: 0 6px 0 #171717;
    cursor: pointer; touch-action: none; transition: transform 0.05s, background 0.1s;
    display: flex; align-items: center; justify-content: center;
  }
  button:active, button.active {
    transform: translateY(4px); box-shadow: 0 2px 0 #171717; background: #3b82f6;
  }
  .btn-stop { background: #dc2626; box-shadow: 0 6px 0 #991b1b; font-size: 18px; }
  .btn-stop:active, .btn-stop.active { background: #ef4444; box-shadow: 0 2px 0 #991b1b; }
  .empty { visibility: hidden; }
  .hint { margin-top: 24px; font-size: 13px; color: #6b7280; }
  .btn-wifi {
    margin-top: 20px; padding: 10px 20px; font-size: 14px; font-weight: 600;
    background: #374151; box-shadow: 0 4px 0 #1f2937; border-radius: 12px; width: auto; height: auto;
  }
  .btn-wifi:active { background: #4b5563; transform: translateY(2px); }
</style>
</head>
<body>
  <h2>ESP32 Car</h2>
  <div id="status">Status: Stopped (S)</div>
  <div class="pad">
    <div class="empty"></div>
    <button data-c="F" aria-label="Forward">&#9650;</button>
    <div class="empty"></div>
    <button data-c="L" aria-label="Left">&#9664;</button>
    <button data-c="S" class="btn-stop" aria-label="Stop">STOP</button>
    <button data-c="R" aria-label="Right">&#9654;</button>
    <div class="empty"></div>
    <button data-c="B" aria-label="Backward">&#9660;</button>
    <div class="empty"></div>
  </div>
  <div class="hint">Hold button to move • Release to stop</div>
  <button id="wifiBtn" class="btn-wifi">Change Wi-Fi Network</button>

<script>
  const statusEl = document.getElementById('status');
  const names = { F: 'Forward', B: 'Backward', L: 'Left', R: 'Right', S: 'Stopped' };
  let currentCmd = 'S';
  let activeBtn = null;
  let inFlight = false;
  let pendingCmd = null;

  function updateUI(c) {
    statusEl.textContent = `Status: ${names[c] || c} (${c})`;
    document.querySelectorAll('.pad button').forEach(b => {
      b.classList.toggle('active', b.dataset.c === c && c !== 'S');
    });
  }

  async function transmit(c) {
    if (inFlight) {
      pendingCmd = c;
      return;
    }
    inFlight = true;
    try {
      await fetch('/cmd', {
        method: 'POST',
        headers: { 'Content-Type': 'application/x-www-form-urlencoded', 'X-Car-Control': '1' },
        body: 'c=' + c,
        keepalive: true
      });
    } catch (e) {}
    inFlight = false;
    if (pendingCmd !== null) {
      const next = pendingCmd;
      pendingCmd = null;
      transmit(next);
    }
  }

  function setCmd(c) {
    if (c === currentCmd && c === 'S') return;
    currentCmd = c;
    updateUI(c);
    transmit(c);
  }

  function stopAll() {
    activeBtn = null;
    setCmd('S');
  }

  document.querySelectorAll('.pad button').forEach(btn => {
    const cmd = btn.dataset.c;
    btn.addEventListener('pointerdown', (e) => {
      e.preventDefault();
      if (btn.setPointerCapture) btn.setPointerCapture(e.pointerId);
      activeBtn = btn;
      setCmd(cmd);
    });
    btn.addEventListener('pointerup', (e) => {
      e.preventDefault();
      stopAll();
    });
    btn.addEventListener('pointercancel', stopAll);
    btn.addEventListener('pointerleave', () => {
      if (activeBtn === btn) stopAll();
    });
    btn.addEventListener('contextmenu', e => e.preventDefault());
  });

  // زرار تغيير الواي فاي
  document.getElementById('wifiBtn').addEventListener('click', async () => {
    if (confirm('Restart ESP32 and open Wi-Fi setup hotspot (ESP32-Car-Setup)?')) {
      statusEl.textContent = 'Resetting Wi-Fi...';
      try {
        await fetch('/reset-wifi', {
          method: 'POST',
          headers: { 'X-Car-Control': '1' }
        });
      } catch (e) {}
      alert('Connect to hotspot "ESP32-Car-Setup" (Pass: 12345678) and open 192.168.4.1');
    }
  });

  setInterval(() => {
    if (currentCmd !== 'S') transmit(currentCmd);
  }, 250);

  window.addEventListener('blur', stopAll);
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) stopAll();
  });
</script>
</body>
</html>
)HTML";

bool authorized() {
  if (!server.authenticate(WEB_USER, WEB_PASSWORD)) {
    server.requestAuthentication();
    return false;
  }
  return true;
}

void handleRoot() {
  if (!authorized()) return;
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html", PAGE);
}

void handleMove() {
  if (!authorized()) return;
  String v = server.arg("c");
  if (server.header("X-Car-Control") != "1" || v.length() != 1 || !strchr("FBLRS", v[0])) {
    server.send(400, "text/plain", "Bad command");
    return;
  }
  char c = v[0];
  xQueueOverwrite(wifiQueue, &c);
  server.send(200, "text/plain", "OK");
}

void handleResetWifi() {
  if (!authorized()) return;
  if (server.header("X-Car-Control") != "1") {
    server.send(400, "text/plain", "Bad request");
    return;
  }
  server.send(200, "text/plain", "Resetting Wi-Fi...");
  shouldResetWifi = true;
}

void webTask(void*) {
  server.begin();
  for (;;) {
    server.handleClient();
    delay(2);
  }
}

void doWifiReset() {
  stopCar();
  Serial.println("\n[WiFi] Resetting saved credentials and restarting...");
  delay(500);
  WiFiManager wm;
  wm.resetSettings();
  delay(1000);
  ESP.restart();
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n=== ESP32 Car Starting ===");

  pinMode(ENA, OUTPUT); digitalWrite(ENA, LOW);
  pinMode(ENB, OUTPUT); digitalWrite(ENB, LOW);
  pinMode(IN1, OUTPUT); pinMode(IN2, OUTPUT);
  pinMode(IN3, OUTPUT); pinMode(IN4, OUTPUT);
  stopCar();

  BT.begin("ESP32_Car");
  Serial.println("Bluetooth Ready: ESP32_Car");

  wifiQueue = xQueueCreate(1, sizeof(char));
  if (!wifiQueue) {
    Serial.println("ERROR: Wi-Fi queue failed");
    return;
  }

  WiFiManager wm;
  wm.setDebugOutput(true);
  wm.setConfigPortalTimeout(180); // 3 دقائق انتظار

  Serial.println("Attempting to connect to saved Wi-Fi...");
  Serial.printf("If it fails, connect to AP: '%s' | Password: '%s' | Open: 192.168.4.1\n", AP_NAME, AP_PASS);

  bool res = wm.autoConnect(AP_NAME, AP_PASS);

  if (!res) {
    Serial.println("Failed to connect to Wi-Fi (Timeout). Bluetooth still works!");
  } else {
    Serial.println("\n=== Wi-Fi Connected! ===");
    Serial.print("SSID: "); Serial.println(WiFi.SSID());
    Serial.print("IP Address: http://");
    Serial.println(WiFi.localIP());

    if (MDNS.begin("esp32car")) {
      Serial.println("mDNS ready: http://esp32car.local");
    } else {
      Serial.println("mDNS failed to start.");
    }

    Serial.printf("Web Login -> User: %s | Pass: %s\n", WEB_USER, WEB_PASSWORD);
    Serial.println("Tip: Click 'Change Wi-Fi Network' in web UI, send 'W' via Bluetooth, or type 'reset' in Serial.");
    Serial.println("========================\n");

    const char* headers[] = { "X-Car-Control" };
    server.collectHeaders(headers, 1);
    server.on("/", HTTP_GET, handleRoot);
    server.on("/cmd", HTTP_POST, handleMove);
    server.on("/reset-wifi", HTTP_POST, handleResetWifi);
    xTaskCreate(webTask, "web", 8192, nullptr, 1, nullptr);
  }
}

void loop() {
  // تنفيذ إعادة ضبط الواي فاي إذا طُلبت من الموقع أو البلوتوث أو السيريال
  if (shouldResetWifi) {
    shouldResetWifi = false;
    doWifiReset();
  }

  // أمر reset من السيريال مونيتور
  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();
    if (cmd.equalsIgnoreCase("reset")) {
      doWifiReset();
    }
  }

  // أوامر البلوتوث (أضفنا W لتغيير الواي فاي و I لمعرفة الـ IP)
  if (BT.available()) {
    char c = (char)BT.read();
    if (toupper((unsigned char)c) == 'W') {
      BT.println("Resetting Wi-Fi! Connect to ESP32-Car-Setup (12345678)");
      shouldResetWifi = true;
    } else if (toupper((unsigned char)c) == 'I') {
      BT.print("IP: http://");
      BT.println(WiFi.localIP());
      BT.println("mDNS: http://esp32car.local");
    } else {
      applyCommand(c, BT_SOURCE);
    }
  }

  char c;
  wl_status_t status = WiFi.status();
  if (wifiQueue && xQueueReceive(wifiQueue, &c, 0) == pdTRUE && status == WL_CONNECTED) {
    applyCommand(c, WIFI_SOURCE);
  }

  if (owner == BT_SOURCE && !BT.hasClient()) stopCar();
  if (owner == WIFI_SOURCE && status != WL_CONNECTED) stopCar();
  if (owner != NONE && (unsigned long)(millis() - lastCommand) > 1500) stopCar();

  static wl_status_t previous = WL_IDLE_STATUS;
  if (status != previous && status == WL_CONNECTED) {
    Serial.print("Wi-Fi reconnected! IP: http://");
    Serial.println(WiFi.localIP());
  }
  previous = status;

  delay(1);
}
