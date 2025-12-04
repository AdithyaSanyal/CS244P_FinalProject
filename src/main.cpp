#include <Arduino.h>
#include <Servo.h>
#include <DHT.h>
#include <WiFi.h>
#include <ArduinoHttpClient.h>
#include <ArduinoJson.h>

// WiFi
#define WIFI_SSID "adithya"
#define WIFI_PASSWORD "werty123"

// EC2 server
const char* EC2_SERVER = "ec2-3-148-205-26.us-east-2.compute.amazonaws.com"; // replace with your EC2 public IP
const int EC2_PORT = 5000;
const char* EC2_PATH = "/data";

// Wiring
const int LDR_PIN = 17;     // light input 
const int SERVO_PIN = 21;   // servo signal
const int LED_PIN    = 1;   // artificial light LED
const int BUZZER_PIN = 2;   // buzzer for local alerts

#define DHTPIN 18
#define DHTTYPE DHT11

DHT dht(DHTPIN, DHTTYPE);
Servo s;

WiFiClient wifiClient; // normal (non secure) client

void connectWiFi() {
  Serial.print("Connecting to WiFi");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  int retries = 0;
  while (WiFi.status() != WL_CONNECTED && retries < 40) {
    delay(250);
    Serial.print(".");
    retries++;
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("WiFi OK, IP = ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("WiFi connect failed");
  }
}

// ADC calibration values
int adcMin = 4095;
int adcMax = 0;

// Send sensor data to Flask /data
void sendToFlask(float t, float h, int ldrRaw, bool isDark, int angle, bool ledOn, bool buzzerOn) {

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[Flask] WiFi not connected, skip POST");
    return;
  }

  HttpClient http(wifiClient, EC2_SERVER, EC2_PORT);

  // Build JSON
  StaticJsonDocument<256> doc;
  doc["temperature"] = t;
  doc["humidity"] = h;
  doc["ldr_raw"] = ldrRaw;
  doc["light"] = isDark ? "dark" : "bright";
  doc["servo"] = angle;
  doc["led"] = ledOn ? 1 : 0;
  doc["buzzer"] = buzzerOn ? 1 : 0;

  String json;
  serializeJson(doc, json);

  Serial.print("[Flask] POST /data  JSON = ");
  Serial.println(json);

  // Send HTTP POST
  http.beginRequest();
  http.post(EC2_PATH);
  http.sendHeader("Content-Type", "application/json");
  http.sendHeader("Content-Length", json.length());
  http.beginBody();
  http.print(json);
  http.endRequest();

  // Read response
  int status = http.responseStatusCode();
  Serial.print("[Flask] HTTP Status: ");
  Serial.println(status);

  String body = http.responseBody();
  Serial.print("[Flask] Body: ");
  Serial.println(body);

  http.stop();
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n=== FULL SYSTEM START ===");

  // init DHT
  dht.begin();

  // pins
  pinMode(LED_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);
  digitalWrite(BUZZER_PIN, LOW);

  // ADC: set attenuation so pin can read up to ~3.3V
  #if defined(analogSetPinAttenuation)
  analogSetPinAttenuation(LDR_PIN, ADC_11db);
  #endif

  // attach servo (ESP32Servo uses the same Servo API)
  s.attach(SERVO_PIN);

  // LDR calibration (sample for 8 seconds)
  Serial.println("Calibrating LDR (8s). Keep the light conditions you want to calibrate for...");
  unsigned long start = millis();
  while (millis() - start < 8000) {
    int v = analogRead(LDR_PIN);
    if (v < adcMin) adcMin = v;
    if (v > adcMax) adcMax = v;
    digitalWrite(LED_PIN, HIGH);
    delay(100);
    digitalWrite(LED_PIN, LOW);
    delay(100);
  }

  // fallback if calibration didn't see much range
  if (adcMax - adcMin < 50) {
    adcMin = 0;
    adcMax = 4095;
  }

  Serial.printf("LDR Calibration Complete: adcMin=%d adcMax=%d\n", adcMin, adcMax);

  connectWiFi();

  Serial.println("=== SYSTEM READY ===\n");
}

void loop() {
  static unsigned long lastPost = 0;
  unsigned long now = millis();

  // Read LDR
  int raw = analogRead(LDR_PIN);
  int v   = constrain(raw, adcMin, adcMax);

  // Simple threshold for "dark"
  int  lightThreshold = (adcMin + adcMax) / 2;
  bool isDark         = (v < lightThreshold);

  // LED control: turn on LED when it is dark
  bool ledOn = isDark;
  digitalWrite(LED_PIN, ledOn ? HIGH : LOW);

  // Read DHT
  float h = dht.readHumidity();
  float t = dht.readTemperature();

  // Servo control
  int angle = 103;
  if (!isnan(h)) {
    if (h < 50) {
      angle = 103;
    } else if (h > 60) {
      angle = 180;
    }
  }
  s.write(angle);

  // Buzzer logic:
  bool tempBad = false;
  bool humBad  = false;

  if (!isnan(t)) {
    if (t < 10.0 || t > 33.0) tempBad = true;
  }

  if (!isnan(h)) {
    if (h < 20.0 || h > 80.0) humBad = true;
  }

  bool alarm    = tempBad || humBad;
  bool buzzerOn = alarm;
  digitalWrite(BUZZER_PIN, buzzerOn ? HIGH : LOW);

  // Print
  Serial.printf(
    "[t=%lus]  LDR=%d  Light=%s  Servo=%d  Temp=%.1fC  Hum=%.1f%%  LED=%s  Buzzer=%s\n",
    now / 1000,
    raw,
    isDark ? "DARK" : "BRIGHT",
    angle,
    isnan(t) ? -1 : t,
    isnan(h) ? -1 : h,
    ledOn    ? "ON" : "OFF",
    buzzerOn ? "ON" : "OFF"
  );

  if (isnan(t) || isnan(h)) {
    Serial.println("DHT: read failed, skip POST");
    delay(500);
    return;
  }

  // 🔹 Reconnect WiFi if dropped
  if (WiFi.status() != WL_CONNECTED) {
    connectWiFi();
  }

  // 🔹 Send to Flask every 5 seconds
  if (now - lastPost >= 5000) {
    sendToFlask(t, h, raw, isDark, angle, ledOn, buzzerOn);
    lastPost = now;
  }

  delay(500);
}
