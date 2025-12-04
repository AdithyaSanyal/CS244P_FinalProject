#include <Arduino.h>
#include <Servo.h>
#include <DHT.h>
#include <WiFi.h>
#include <ArduinoHttpClient.h>
#include <ArduinoJson.h>

// -------------------- WiFi configuration --------------------

// Replace with your WiFi network credentials
#define WIFI_SSID "adithya"
#define WIFI_PASSWORD "werty123"

// -------------------- EC2 / Flask server config --------------------

// EC2 hostname or public IP
const char* EC2_SERVER = "ec2-3-148-205-26.us-east-2.compute.amazonaws.com"; // replace with your EC2 public IP
// Flask server port
const int EC2_PORT = 5000;
// Endpoint that receives JSON data
const char* EC2_PATH = "/data";

// Wiring
// Analog input pin for LDR
const int LDR_PIN = 17;
// Servo control signal pin
const int SERVO_PIN = 21;
// LED output pin (artificial light)
const int LED_PIN    = 1;
// Buzzer output pin (alarm indication)
const int BUZZER_PIN = 2;

// DHT sensor configuration
#define DHTPIN 18
#define DHTTYPE DHT11

// DHT11 object
DHT dht(DHTPIN, DHTTYPE);
// Servo object
Servo s;

// Plain TCP client used by ArduinoHttpClient
WiFiClient wifiClient;

// -------------------- WiFi helper --------------------

// Connects ESP32 to the configured WiFi network.
// Tries up to 40 times, then prints an error if it fails.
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

// -------------------- LDR calibration state --------------------

// During setup you measure min and max ADC values from the LDR.
// These are used to compute a simple light threshold.
int adcMin = 4095;
int adcMax = 0;

// -------------------- HTTP POST to Flask backend --------------------

// Sends one JSON packet with all sensor and actuator state.
// t        - temperature (Celsius)
// h        - humidity (percent)
// ldrRaw   - raw ADC value from LDR
// isDark   - true if environment is considered dark
// angle    - current servo angle
// ledOn    - true if LED is ON
// buzzerOn - true if buzzer is ON
void sendToFlask(float t, float h, int ldrRaw, bool isDark, int angle, bool ledOn, bool buzzerOn) {

  // If WiFi is down, skip sending to avoid blocking
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[Flask] WiFi not connected, skip POST");
    return;
  }

  // Create HTTP client for EC2 server
  HttpClient http(wifiClient, EC2_SERVER, EC2_PORT);

  // Build JSON document to send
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

  // Prepare HTTP POST request
  http.beginRequest();
  http.post(EC2_PATH);
  http.sendHeader("Content-Type", "application/json");
  http.sendHeader("Content-Length", json.length());
  http.beginBody();
  http.print(json);
  http.endRequest();

  // Read HTTP status code
  int status = http.responseStatusCode();
  Serial.print("[Flask] HTTP Status: ");
  Serial.println(status);

  // Read HTTP response body (if any)
  String body = http.responseBody();
  Serial.print("[Flask] Body: ");
  Serial.println(body);
  // Close connection
  http.stop();
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n=== FULL SYSTEM START ===");

  // Initialize DHT11 sensor
  dht.begin();

  // Configure output pins
  pinMode(LED_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);
  digitalWrite(BUZZER_PIN, LOW);

  // Configure ADC attenuation so LDR pin can read up to about 3.3 V
  #if defined(analogSetPinAttenuation)
  analogSetPinAttenuation(LDR_PIN, ADC_11db);
  #endif

  // attach servo to pin (ESP32Servo uses the same Servo API)
  s.attach(SERVO_PIN);

  // LDR calibration (sample for 8 seconds)
  Serial.println("Calibrating LDR (8s). Keep the light conditions you want to calibrate for...");
  unsigned long start = millis();
  while (millis() - start < 8000) {
    int v = analogRead(LDR_PIN);
    if (v < adcMin) adcMin = v;
    if (v > adcMax) adcMax = v;
    // Blink LED during calibration so you know it is running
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

  // Connect to WiFi network
  connectWiFi();

  Serial.println("=== SYSTEM READY ===\n");
}

void loop() {
  // Used to throttle HTTP POST rate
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

  // Alarm is active if either temp or humidity is out of range
  bool alarm    = tempBad || humBad;
  bool buzzerOn = alarm;
  digitalWrite(BUZZER_PIN, buzzerOn ? HIGH : LOW);

  // -------- Serial debug printout --------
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

  // -------- WiFi health check --------
  // Try to reconnect if WiFi dropped during operation.
  if (WiFi.status() != WL_CONNECTED) {
    connectWiFi();
  }

  // -------- Periodic POST to Flask backend --------
  // Send data every 5 seconds.
  if (now - lastPost >= 5000) {
    sendToFlask(t, h, raw, isDark, angle, ledOn, buzzerOn);
    lastPost = now;
  }

  // Small delay to avoid busy loop
  delay(500);
}
