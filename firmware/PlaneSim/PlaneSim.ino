/*
  PlaneSim: tilt-controlled flight simulator
  ESP32-S3 (DevKitC-1) + MPU6050 (GY-521)

  Tilt the breadboard like a plane: tilt left/right to bank and turn,
  tilt forward/back to dive and climb. The ESP32-S3 makes its own Wi-Fi
  network and serves the game, so it works anywhere (no internet needed).

  HOW TO PLAY
   1. Upload this sketch (Tools > Board > "ESP32S3 Dev Module").
   2. Keep the breadboard still and level while it starts (LED blue, ~2 s).
   3. On your phone or computer, join Wi-Fi  "PlaneSim-ESP32"  password  "flyhigh123".
   4. Open  http://192.168.4.1  and fly. Fly through the yellow rings to score.
   5. Press the BOOT button (or "Re-center" on the page) to make the
      current tilt count as "level".

  WIRING (only the 3V3 side of the board is used, see the README):
     MPU6050 VCC -> 3V3
     MPU6050 GND -> GND
     MPU6050 SCL -> GPIO 9
     MPU6050 SDA -> GPIO 8
     (XDA, XCL, AD0 and INT stay unconnected)

  No extra libraries needed: only the esp32 board package (3.x).
*/

#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <ESPmDNS.h>
#include "mbedtls/sha1.h"
#include "mbedtls/base64.h"
#include "page.h"

// ---------- settings ----------
const char *AP_SSID = "PlaneSim-ESP32";
const char *AP_PASS = "flyhigh123";   // at least 8 characters
int PIN_SDA = 8;                      // the sketch also searches other pins if the MPU6050 isn't here
int PIN_SCL = 9;
const int PIN_BOOT = 0;               // the BOOT button on the board: re-center
uint8_t MPU_ADDR = 0x68;              // found automatically (0x68, or 0x69 if AD0 is wired to 3V3)
const float ALPHA = 0.98;             // complementary filter: how much to trust the gyro
// Controller directions, saved on the board (so every browser and phone gets the same setup).
// bit 0 = swap pitch and roll, bit 1 = flip left/right, bit 2 = flip climb/dive. The game's 2-step setup sets it.
uint8_t mapBits = 0b010;
Preferences prefs;
bool apMode = false;          // true = only the board's own Wi-Fi is on (no home Wi-Fi saved, or it couldn't join)
const IPAddress AP_IP(192, 168, 50, 1);   // the board's own Wi-Fi (its own range, so it never clashes with a home network)

WebServer server(80);
WiFiServer wsServer(81);   // live data to the game (WebSocket)
DNSServer dns;            // answers every name with the ESP32-S3, so phones stay connected

// ---------- sensor state ----------
float gyroBias[3] = {0, 0, 0};
float roll = 0, pitch = 0, yaw = 0;   // degrees, filtered
float rollZero = 0, pitchZero = 0;    // "level" offsets (re-center)
float gx = 0, gy = 0, gz = 0;         // deg/s (bias removed)
bool mpuOk = false;
uint32_t lastMicros = 0;
uint32_t lastClientMs = 0;

void ledColor(uint8_t r, uint8_t g, uint8_t b) {
#ifdef RGB_BUILTIN
  rgbLedWrite(RGB_BUILTIN, r, g, b);
#endif
}

void mpuWrite(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(reg);
  Wire.write(val);
  Wire.endTransmission();
}

bool mpuRead(uint8_t reg, uint8_t *buf, uint8_t n) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(MPU_ADDR, n) != n) return false;
  for (uint8_t i = 0; i < n; i++) buf[i] = Wire.read();
  return true;
}

// Reads accel (g) and gyro (deg/s). Returns false if the sensor didn't answer.
bool readRaw(float a[3], float g[3]) {
  uint8_t b[14];
  if (!mpuRead(0x3B, b, 14)) return false;
  for (int i = 0; i < 3; i++) {
    a[i] = (int16_t)(b[i * 2] << 8 | b[i * 2 + 1]) / 8192.0;      // +-4 g
    g[i] = (int16_t)(b[8 + i * 2] << 8 | b[9 + i * 2]) / 65.5;    // +-500 deg/s
  }
  return true;
}

bool answers(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

// Looks for the MPU6050: first on GPIO 8/9, then swapped, then on every usable pin of the 3V3 side.
bool findMPU() {
  const int pins[] = {8, 9, 3, 46, 4, 5, 6, 7, 15, 16, 17, 18, 10, 11, 12, 13, 14};
  const int n = sizeof(pins) / sizeof(pins[0]);
  for (int i = -2; i < n * n; i++) {
    int sda, scl;
    if (i == -2) { sda = 8; scl = 9; }
    else if (i == -1) { sda = 9; scl = 8; }
    else { sda = pins[i / n]; scl = pins[i % n]; if (sda == scl) continue; }
    Wire.end();
    Wire.begin(sda, scl, 100000);
    Wire.setTimeOut(20);
    for (uint8_t a : {0x68, 0x69}) {
      if (answers(a)) {
        PIN_SDA = sda; PIN_SCL = scl; MPU_ADDR = a;
        Wire.setClock(400000);
        Serial.printf("Found the MPU6050 at address 0x%02X on SDA = GPIO %d, SCL = GPIO %d\n", a, sda, scl);
        if (sda != 8 || scl != 9) Serial.println("(That's not GPIO 8/9, but it works: the sketch will use these pins.)");
        return true;
      }
    }
  }
  // Nothing found: list anything at all on GPIO 8/9 to help find the problem
  Wire.end();
  Wire.begin(8, 9, 100000);
  Serial.print("No MPU6050 found. Devices on GPIO 8/9: ");
  int found = 0;
  for (uint8_t a = 1; a < 127; a++) if (answers(a)) { Serial.printf("0x%02X ", a); found++; }
  Serial.println(found ? "" : "none");
  // The MPU6050 board pulls its SDA and SCL up to 3.3 V, so a pin wired to them reads HIGH
  // even with the ESP32-S3's weak pull-down on. This shows which GPIOs the wires really touch.
  Wire.end();
  Serial.print("GPIO pins connected to the MPU6050's SDA/SCL wires: ");
  int high = 0;
  for (int i = 0; i < n; i++) {
    pinMode(pins[i], INPUT_PULLDOWN);
    delay(2);
    if (digitalRead(pins[i]) == HIGH) { Serial.printf("GPIO %d  ", pins[i]); high++; }
    pinMode(pins[i], INPUT);
  }
  Serial.println(high ? "" : "none (the SDA/SCL wires aren't touching any pin on this side)");
  return false;
}

// Wakes the MPU6050 and sets it up. Also used again if it resets itself and falls asleep.
void mpuConfig() {
  mpuWrite(0x6B, 0x01);  // wake up, clock from gyro X
  delay(50);
  mpuWrite(0x1A, 0x03);  // low-pass filter ~44 Hz (less wobble)
  mpuWrite(0x1B, 0x08);  // gyro +-500 deg/s
  mpuWrite(0x1C, 0x08);  // accel +-4 g
  mpuWrite(0x19, 0x04);  // 200 Hz sample rate
}

bool mpuBegin() {
  uint8_t who = 0;
  if (!findMPU()) return false;
  if (!mpuRead(0x75, &who, 1)) return false;
  Serial.printf("MPU6050 found, WHO_AM_I = 0x%02X\n", who);
  mpuConfig();
  return true;
}

void accelAngles(const float a[3], float &r, float &p) {
  r = atan2f(a[1], a[2]) * 57.2958f;
  p = atan2f(-a[0], sqrtf(a[1] * a[1] + a[2] * a[2])) * 57.2958f;
}

// Keep still: averages the gyro to find its bias, and sets the start angles.
void calibrate() {
  ledColor(0, 0, 40);
  Serial.println("Calibrating: keep the breadboard still and level...");
  float sum[3] = {0, 0, 0}, a[3], g[3], ra = 0, pa = 0;
  int n = 0;
  for (int i = 0; i < 400; i++) {
    if (readRaw(a, g)) {
      for (int k = 0; k < 3; k++) sum[k] += g[k];
      float r, p;
      accelAngles(a, r, p);
      ra += r; pa += p; n++;
    }
    delay(5);
  }
  if (n > 0) {
    for (int k = 0; k < 3; k++) gyroBias[k] = sum[k] / n;
    roll = ra / n; pitch = pa / n; yaw = 0;
    rollZero = roll; pitchZero = pitch;
  }
  Serial.printf("Gyro bias: %.2f %.2f %.2f deg/s\n", gyroBias[0], gyroBias[1], gyroBias[2]);
  lastMicros = micros();
}

void recenter() {
  rollZero = roll;
  pitchZero = pitch;
  yaw = 0;
  Serial.println("Re-centered: this tilt is now level.");
}

void updateSensor() {
  float a[3], g[3];
  if (!readRaw(a, g)) { mpuOk = false; return; }
  mpuOk = true;
  // A working MPU6050 always has a little noise. If every number stays exactly the same for half a second,
  // it has reset itself (for example after a power blip from a loose wire) and is asleep: wake it up again.
  static float la[3], lg[3];
  static uint16_t same = 0;
  bool eq = true;
  for (int i = 0; i < 3; i++) { if (a[i] != la[i] || g[i] != lg[i]) eq = false; la[i] = a[i]; lg[i] = g[i]; }
  same = eq ? same + 1 : 0;
  if (same >= 100) {
    Serial.println("MPU6050 stopped updating (it went to sleep): waking it up again.");
    mpuConfig();
    same = 0;
    return;
  }
  uint32_t now = micros();
  float dt = (now - lastMicros) / 1e6f;
  lastMicros = now;
  if (dt <= 0 || dt > 0.1f) dt = 0.005f;
  gx = g[0] - gyroBias[0];
  gy = g[1] - gyroBias[1];
  gz = g[2] - gyroBias[2];
  float ar, ap;
  accelAngles(a, ar, ap);
  roll = ALPHA * (roll + gx * dt) + (1 - ALPHA) * ar;
  pitch = ALPHA * (pitch + gy * dt) + (1 - ALPHA) * ap;
  yaw += gz * dt;
}

float rawRoll() { return roll - rollZero; }
float rawPitch() { return pitch - pitchZero; }
float outRoll() { float r = (mapBits & 1) ? rawPitch() : rawRoll(); return (mapBits & 2) ? -r : r; }
float outPitch() { float p = (mapBits & 1) ? rawRoll() : rawPitch(); return (mapBits & 4) ? -p : p; }
// Commands from the game: "c" = re-center, "m0".."m7" = set and save the controller directions
void command(char c0, char c1) {
  if (c0 == 'c') recenter();
  if (c0 == 'm' && c1 >= '0' && c1 <= '7') {
    mapBits = c1 - '0';
    prefs.putUChar("map", mapBits);
    Serial.printf("Controller directions saved on the board (%d).\n", mapBits);
  }
}

// ---------- WebSocket: up to 4 game pages at once (PC, phone, extra tabs), 50 updates a second ----------
const int WS_MAX = 4;
WiFiClient wsc[WS_MAX];
bool wsOn[WS_MAX] = {false, false, false, false};
uint32_t wsSince[WS_MAX] = {0, 0, 0, 0};

void wsAccept() {
  WiFiClient c = wsServer.accept();
  if (!c) return;
  c.setTimeout(1);
  String key;
  uint32_t t0 = millis();
  while (c.connected() && millis() - t0 < 1000) {        // read the request headers
    String line = c.readStringUntil('\n');
    line.trim();
    if (line.length() == 0) break;
    if (line.startsWith("Sec-WebSocket-Key:")) { key = line.substring(18); key.trim(); }
  }
  if (key.length() == 0) { c.stop(); return; }
  key += "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
  uint8_t sha[20];
  mbedtls_sha1((const uint8_t *)key.c_str(), key.length(), sha);
  uint8_t acc[40];
  size_t olen = 0;
  mbedtls_base64_encode(acc, sizeof(acc) - 1, &olen, sha, 20);
  acc[olen] = 0;
  c.printf("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n", (char *)acc);
  c.setNoDelay(true);
  int slot = -1;                                        // a free slot, or else the oldest one
  for (int i = 0; i < WS_MAX; i++) if (!wsOn[i]) { slot = i; break; }
  if (slot < 0) { slot = 0; for (int i = 1; i < WS_MAX; i++) if (wsSince[i] < wsSince[slot]) slot = i; wsc[slot].stop(); }
  wsc[slot] = c; wsOn[slot] = true; wsSince[slot] = millis();
  Serial.printf("Game connected (live link %d).\n", slot + 1);
}

void wsDrop(int i) { wsc[i].stop(); wsOn[i] = false; Serial.printf("Game disconnected (live link %d).\n", i + 1); }

void wsSend(int i, const char *txt) {
  size_t n = strlen(txt);
  if (n > 125) return;
  uint8_t frame[2 + 125];
  frame[0] = 0x81; frame[1] = n;
  memcpy(frame + 2, txt, n);
  if (wsc[i].write(frame, n + 2) != n + 2) wsDrop(i);
}

// Reads messages from a game page: "c" = re-center, "m0".."m7" = directions. Answers pings, handles close.
void wsRead(int i) {
  WiFiClient &ws = wsc[i];
  while (wsOn[i] && ws.available() >= 2) {
    uint8_t h[2];
    ws.read(h, 2);
    uint8_t op = h[0] & 0x0F;
    size_t len = h[1] & 0x7F;
    if (len == 126) { uint8_t e[2]; ws.read(e, 2); len = e[0] << 8 | e[1]; }
    uint8_t mask[4] = {0, 0, 0, 0};
    if (h[1] & 0x80) ws.read(mask, 4);
    uint8_t buf[64];
    size_t got = 0;
    for (size_t k = 0; k < len; k++) {
      int b = -1;
      uint32_t t0 = millis();
      while (b < 0 && millis() - t0 < 50) b = ws.read();
      if (b < 0) break;
      if (got < sizeof(buf)) buf[got++] = (uint8_t)b ^ mask[k % 4];
    }
    if (op == 0x8) { wsDrop(i); return; }
    if (op == 0x9) { uint8_t pong[2] = {0x8A, 0}; ws.write(pong, 2); }
    if (op == 0x1 && got >= 1) command(buf[0], got > 1 ? buf[1] : 0);
  }
}

void wsLoop() {
  if (wsServer.hasClient()) wsAccept();
  static uint32_t lastSend = 0;
  bool sendNow = millis() - lastSend >= 20;              // 50 times a second
  if (sendNow) lastSend = millis();
  char buf[100];
  snprintf(buf, sizeof(buf), "{\"ok\":%s,\"roll\":%.1f,\"pitch\":%.1f,\"rr\":%.1f,\"rp\":%.1f,\"map\":%d}",
           mpuOk ? "true" : "false", outRoll(), outPitch(), rawRoll(), rawPitch(), mapBits);
  for (int i = 0; i < WS_MAX; i++) {
    if (!wsOn[i]) continue;
    if (!wsc[i].connected()) { wsDrop(i); continue; }
    wsRead(i);
    if (wsOn[i] && sendNow) { wsSend(i, buf); lastClientMs = millis(); }
  }
}

// ---------- web ----------
// Phones check "is there internet?" when they join a Wi-Fi. Saying yes keeps them connected.
void handleOk204() { server.send(204, "text/plain", ""); }
void handleApple() { server.send(200, "text/html", "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>"); }
void handleWinTest() { server.send(200, "text/plain", "Microsoft Connect Test"); }
void handleNcsi() { server.send(200, "text/plain", "Microsoft NCSI"); }

void handleRoot() {
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html", PAGE_HTML);
}

void handleData() {
  lastClientMs = millis();
  char buf[160];
  snprintf(buf, sizeof(buf),
           "{\"ok\":%s,\"roll\":%.2f,\"pitch\":%.2f,\"yaw\":%.1f,\"gx\":%.1f,\"gy\":%.1f,\"gz\":%.1f}",
           mpuOk ? "true" : "false", outRoll(), outPitch(), yaw, gx, gy, gz);
  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "application/json", buf);
}

void handleCenter() {
  recenter();
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "text/plain", "ok");
}

void setup() {
  Serial.begin(115200);
#if ARDUINO_USB_CDC_ON_BOOT
  Serial.setTxTimeoutMs(0);   // never wait for the USB cable: the game must keep running when nothing reads it
#endif
  delay(300);
  pinMode(PIN_BOOT, INPUT_PULLUP);
  prefs.begin("planesim", false);
  mapBits = prefs.getUChar("map", 0b010);

  while (!mpuBegin()) {
    Serial.println("MPU6050 not found! Check: VCC -> 3V3 (not 5V), GND -> GND, SDA -> GPIO 8, SCL -> GPIO 9,");
    Serial.println("each wire in the same breadboard row as the pin, and the MPU6050's pins soldered. Trying again...");
    ledColor(40, 0, 0);   // red: wiring problem
    delay(2000);
  }
  calibrate();

  // 1) Join the home Wi-Fi if one is saved on the board (sent once over USB, never stored in the code)
  String ssid = prefs.getString("ssid", ""), pass = prefs.getString("pass", "");
  if (ssid.length()) {
    WiFi.mode(WIFI_AP_STA);   // home Wi-Fi AND the board's own network, at the same time
    WiFi.setSleep(false);   // no Wi-Fi power saving: steadier connection
    WiFi.setHostname("planesim");
    WiFi.begin(ssid.c_str(), pass.c_str());
    Serial.printf("Joining the home Wi-Fi \"%s\"", ssid.c_str());
    for (int i = 0; i < 40 && WiFi.status() != WL_CONNECTED; i++) { delay(500); Serial.print("."); }
    Serial.println();
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("Connected! Open http://%s  or  http://planesim.local\n", WiFi.localIP().toString().c_str());
  } else {
    apMode = true;
    WiFi.mode(WIFI_AP);   // no home Wi-Fi: stop trying, just make its own network
  }
  // 2) Its own Wi-Fi network is always on too, so any phone or computer can join it directly
  WiFi.softAPConfig(AP_IP, AP_IP, IPAddress(255, 255, 255, 0));
  WiFi.softAP(AP_SSID, AP_PASS);
  WiFi.setSleep(false);
  Serial.printf("Its own Wi-Fi \"%s\" (password %s) is on too: join it and open http://%s\n", AP_SSID, AP_PASS, WiFi.softAPIP().toString().c_str());
  MDNS.begin("planesim");
  MDNS.addService("http", "tcp", 80);

  server.on("/", handleRoot);
  server.on("/data", handleData);
  server.on("/center", handleCenter);
  server.on("/generate_204", handleOk204);
  server.on("/gen_204", handleOk204);
  server.on("/hotspot-detect.html", handleApple);
  server.on("/library/test/success.html", handleApple);
  server.on("/connecttest.txt", handleWinTest);
  server.on("/ncsi.txt", handleNcsi);
  server.onNotFound(handleRoot);   // phones' "sign in to network" pages land on the game too
  server.begin();
  wsServer.begin();
  wsServer.setNoDelay(true);
  dns.start(53, "*", WiFi.softAPIP());   // on the board's own Wi-Fi, every web address opens the game
}

void loop() {
  server.handleClient();
  dns.processNextRequest();
  wsLoop();

  static uint32_t lastRead = 0;
  if (micros() - lastRead >= 5000) {   // 200 times a second
    lastRead = micros();
    updateSensor();
  }

  // BOOT button: re-center (wait for release so one press = one re-center)
  static bool wasDown = false;
  bool down = digitalRead(PIN_BOOT) == LOW;
  if (down && !wasDown) recenter();
  wasDown = down;

  // LED: red = sensor problem, green = someone is flying, dim white = waiting
  static uint32_t lastLed = 0;
  if (millis() - lastLed > 200) {
    lastLed = millis();
    if (!mpuOk) ledColor(40, 0, 0);
    else if (millis() - lastClientMs < 1500) ledColor(0, 30, 0);
    else ledColor(6, 6, 6);
  }

  // USB: the game can control the plane over the cable (no Wi-Fi). "c" from the game = re-center.
  // Commands over USB, one per line: "c" re-center, "m0".."m7" directions, "w<name>|<password>" home Wi-Fi ("w" alone forgets it)
  static String line;
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == '\n' || ch == '\r') {
      if (line == "c") command('c', 0);
      else if (line.length() == 2 && line[0] == 'm') command('m', line[1]);
      else if (line.length() >= 1 && line[0] == 'w') {
        int tab = line.indexOf('\t');
        if (tab < 0) tab = line.indexOf('|');               // "w<name>|<password>" also works (easy to type in the Serial Monitor)
        prefs.putString("ssid", tab > 1 ? line.substring(1, tab) : "");
        prefs.putString("pass", tab > 1 ? line.substring(tab + 1) : "");
        Serial.println(tab > 1 ? "Home Wi-Fi saved on the board. Restarting..." : "Home Wi-Fi forgotten. Restarting...");
        delay(300);
        ESP.restart();
      }
      line = "";
    } else if (line.length() < 200) line += ch;
  }

  // Serial: angles 50 times a second (the game's USB mode reads these; also works with Tools > Serial Plotter)
  static uint32_t lastPrint = 0;
  if (millis() - lastPrint >= 20 && Serial.availableForWrite() > 100) {   // skip when nobody is reading the cable
    lastPrint = millis();
    Serial.printf("roll:%.1f pitch:%.1f yaw:%.1f raw:%.1f,%.1f map:%d\n", outRoll(), outPitch(), yaw, rawRoll(), rawPitch(), mapBits);
  }
}
