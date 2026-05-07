// =============================================================
//  FIAP IoT — Sprint 1
//  ESP32 reads three sensors (DHT22, MPU6050, potentiometer)
//  representing motor temperature / vibration / current,
//  publishes to HiveMQ Cloud over MQTT/TLS at 1 Hz.
// =============================================================

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <math.h>
#include <time.h>

#include <Wire.h>
#include <DHT.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>

#include "secrets.h"

// ---- Pins ----------------------------------------------------
static const int  PIN_DHT_DATA   = 15;   // 1-Wire (with 10k pull-up)
static const int  PIN_I2C_SDA    = 21;   // I²C SDA → MPU6050
static const int  PIN_I2C_SCL    = 22;   // I²C SCL → MPU6050
static const int  PIN_POT_ADC    = 34;   // ADC1_CH6 (input-only)
static const int  PIN_LED_HB     = 2;    // green: heartbeat
static const int  PIN_LED_ALARM  = 4;    // red:   overheat
static const int  DHT_TYPE       = DHT22;

// ---- Calibration ---------------------------------------------
// Potentiometer is mapped to a "current sensor" 0–10 A range.
// Real CT clamps would output a small AC voltage scaled by the
// transformer turns ratio; here we model the post-conditioning
// DC reading.
static const float CURRENT_FULL_SCALE_A = 10.0f;
static const float ADC_MAX               = 4095.0f;  // 12-bit
static const float T_ALARM_C             = 70.0f;
static const uint32_t LOOP_MS            = 1000;     // 1 Hz

// ---- Globals -------------------------------------------------
WiFiClientSecure  net;          // for MQTT
WiFiClientSecure  httpsClient;  // for HTTPS POST to n8n
PubSubClient      mqtt(net);
DHT               dht(PIN_DHT_DATA, DHT_TYPE);
Adafruit_MPU6050  mpu;

static bool  hb_state       = false;
static float last_temp_c    = 25.0f;   // last good DHT read

// ---- Helpers -------------------------------------------------
static String isoNowUTC() {
  time_t now = time(nullptr);
  struct tm tmv;
  gmtime_r(&now, &tmv);
  char buf[32];
  strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tmv);
  return String(buf);
}

static void connectWiFi() {
  Serial.printf("[WiFi] connecting to \"%s\"", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    Serial.print('.');
  }
  Serial.printf(" ok, IP=%s\n", WiFi.localIP().toString().c_str());
}

static void syncTime() {
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  Serial.print("[NTP] syncing");
  while (time(nullptr) < 1700000000) {
    delay(250);
    Serial.print('.');
  }
  Serial.println(" ok");
}

static void postToN8N(const char* json, size_t len) {
  // Primary ingestion path: HTTPS POST to n8n webhook.
  // Runs after MQTT publish — independent of broker subscriber chain.
  HTTPClient http;
  if (!http.begin(httpsClient, N8N_WEBHOOK_URL)) {
    Serial.println("[HTTP] begin() failed");
    return;
  }
  http.addHeader("Content-Type", "application/json");
  const int code = http.POST((uint8_t*)json, len);
  if (code <= 0) {
    Serial.printf("[HTTP] n8n FAIL: %s\n", http.errorToString(code).c_str());
  } else if (code != 200 && code != 201) {
    Serial.printf("[HTTP] n8n -> %d\n", code);
  }
  http.end();
}

static void connectMQTT() {
  // Dev shortcut: skip CA validation. Production: setCACert(...).
  net.setInsecure();
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setBufferSize(512);

  while (!mqtt.connected()) {
    Serial.printf("[MQTT] connecting to %s:%d as %s ... ",
                  MQTT_HOST, MQTT_PORT, MQTT_USER);
    if (mqtt.connect(MQTT_CLIENT_ID, MQTT_USER, MQTT_PASS)) {
      Serial.println("ok");
    } else {
      Serial.printf("fail rc=%d, retry in 3s\n", mqtt.state());
      delay(3000);
    }
  }
}

static void initSensors() {
  dht.begin();

  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  if (!mpu.begin()) {
    Serial.println("[MPU] not found on I²C bus — check SDA/SCL/VCC/GND");
    while (true) delay(1000);
  }
  mpu.setAccelerometerRange(MPU6050_RANGE_8_G);
  mpu.setGyroRange(MPU6050_RANGE_500_DEG);
  mpu.setFilterBandwidth(MPU6050_BAND_21_HZ);
  Serial.println("[MPU] initialized (range=8g, bw=21Hz)");

  analogReadResolution(12);
  Serial.println("[ADC] resolution set to 12-bit");
}

// ---- Setup / loop --------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println();
  Serial.println("=== Sprint1 — FIAP IoT firmware (sensors) ===");
  Serial.printf("Asset TAG : %s\n", ASSET_TAG);
  Serial.printf("MQTT topic: %s\n", MQTT_TOPIC);

  pinMode(PIN_LED_HB,    OUTPUT);
  pinMode(PIN_LED_ALARM, OUTPUT);
  digitalWrite(PIN_LED_HB,    LOW);
  digitalWrite(PIN_LED_ALARM, LOW);

  initSensors();
  connectWiFi();
  syncTime();
  httpsClient.setInsecure();   // dev shortcut — skip cert chain validation
  connectMQTT();
}

void loop() {
  if (!mqtt.connected()) connectMQTT();
  mqtt.loop();

  // 1) Temperature — DHT22 over 1-Wire. NaN on read failure (rare).
  float t = dht.readTemperature();
  if (!isnan(t)) last_temp_c = t;
  const float temperature_c = last_temp_c;

  // 2) Vibration — derived from MPU6050 accelerometer magnitude
  //    minus 1 g (gravity baseline). When the part is at rest,
  //    vibration ≈ 0 g; when shaken / tilted it grows.
  sensors_event_t accel, gyro, temp_event;
  mpu.getEvent(&accel, &gyro, &temp_event);
  const float ax = accel.acceleration.x;
  const float ay = accel.acceleration.y;
  const float az = accel.acceleration.z;
  const float mag_ms2     = sqrtf(ax*ax + ay*ay + az*az);
  const float vibration_g = fabsf(mag_ms2 - 9.81f) / 9.81f;

  // 3) Current — potentiometer wiper voltage (0–3.3V) mapped
  //    linearly to 0–10 A. Mirrors a Hall-effect / CT sensor
  //    feeding an ADC after signal conditioning.
  const int   adc_raw   = analogRead(PIN_POT_ADC);
  const float current_a = (adc_raw / ADC_MAX) * CURRENT_FULL_SCALE_A;

  // 4) Timestamp + serial trace
  const String iso = isoNowUTC();
  Serial.printf("[%s] tag=%s T=%.2fC I=%.2fA V=%.3fg\n",
                iso.c_str(), ASSET_TAG,
                temperature_c, current_a, vibration_g);

  // 5) MQTT publish (flat JSON — matches Supabase columns)
  JsonDocument doc;
  doc["tag"]         = ASSET_TAG;
  doc["ts"]          = iso;
  doc["temperature"] = roundf(temperature_c * 100.0f) / 100.0f;
  doc["current"]     = roundf(current_a     * 100.0f) / 100.0f;
  doc["vibration"]   = roundf(vibration_g   * 1000.0f) / 1000.0f;

  char payload[256];
  const size_t n = serializeJson(doc, payload, sizeof(payload));
  mqtt.publish(MQTT_TOPIC, (const uint8_t*)payload, n, false);

  // 5b) Mirror payload to n8n via HTTPS — primary ingestion path.
  //     MQTT publish above is for broker observability; this is what
  //     actually feeds the Supabase pipeline.
  postToN8N(payload, n);

  // 6) Visual feedback
  hb_state = !hb_state;
  digitalWrite(PIN_LED_HB,    hb_state ? HIGH : LOW);
  digitalWrite(PIN_LED_ALARM, temperature_c > T_ALARM_C ? HIGH : LOW);

  delay(LOOP_MS);
}
