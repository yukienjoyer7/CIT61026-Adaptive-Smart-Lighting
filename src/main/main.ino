// =====================================================================
// Sistem Pencahayaan Adaptif Berbasis Edge Computing dengan
// Optimasi Energi dan Deteksi Anomali Aktuator Menggunakan ESP32-S3
// ---------------------------------------------------------------------
// Board : ESP32S3 Dev Module (YD-ESP32-23, ESP32-S3-N16R8)
// Core  : esp32 by Espressif Systems 4.0.0 (Arduino IDE 2.3.11)
// Tools : Flash 16MB, PSRAM OPI, USB CDC On Boot: Disabled, 115200 baud
//
// Wiring (semua daya dari pin 3V3, pin 5Vin TIDAK dipakai):
//   LDR      : 3V3 -> LDR -> titik tengah -> GPIO4 ; titik tengah -> 10k -> GND
//   PIR      : VCC -> 3V3 ; OUT -> GPIO5 ; GND -> GND
//   LED      : GPIO6 -> resistor (220/560 ohm) -> LED(+) ; LED(-) -> GND
//   HC-SR04  : Vcc -> 3V3 ; Trig -> GPIO7 ; Echo -> GPIO15 ; Gnd -> GND
//
// Perintah Serial Monitor (kirim satu huruf):
//   a = mode adaptif   b = mode baseline (ON/OFF, timeout tetap 60 s)
//   r = reset counter energi/aktivasi/pesan   s = tampilkan status
//
// PENTING: semua konstanta bertanda [KALIBRASI] masih nilai awal.
// Ganti dengan hasil pengukuran Anda sendiri di tahap yang disebutkan.
// =====================================================================

#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include <sys/time.h>
#include "mqtt_client.h"
#include "config.h"
#include "control.h"
#include "sensors.h"

#if ENABLE_CLOUD
#include "secrets.h"          // WIFI_SSID, WIFI_PASS, TB_HOST, TB_TOKEN, TB_CA_CERT (jangan di-commit)
#endif

uint32_t lastLogMs = 0, lastTeleMs = 0;

uint32_t msgsGenerated = 0, msgsSent = 0, msgsDropped = 0;
uint32_t countersResetMs = 0;

// ---------------- MQTT (esp-mqtt bawaan ESP-IDF, non-blocking) ----------------
esp_mqtt_client_handle_t mqtt = nullptr;
volatile bool mqttUp = false;
bool     mqttStarted = false;
uint32_t wifiUpSince = 0;

char    qbuf[BUF_N][MSG_LEN];
uint8_t qHead = 0, qTail = 0, qCount = 0;

// =====================================================================
// ---------------- Telemetri ----------------
bool timeValid() { return time(nullptr) > 1700000000; }

long long epochMs() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return (long long)tv.tv_sec * 1000LL + tv.tv_usec / 1000;
}

void buildValues(char* buf, size_t n, uint32_t now) {
  snprintf(buf, n,
    "{\"light_adc\":%d,\"ambient_light_est\":%d,\"motion_detected\":%s,"
    "\"motion_rate\":%.2f,\"pwm_duty\":%.1f,\"adaptive_timeout_s\":%lu,"
    "\"lamp_state\":\"%s\","
    "\"activation_count\":%lu,\"energy_proxy_s\":%.1f,"
    "\"presence_detected\":%s,\"distance_cm\":%.1f,\"mode\":\"%s\"}",
    lightAdc, (int)ambient, motionLatched ? "true" : "false",
    motionRate(now), dutyNow * 100.0f / DUTY_MAX, (unsigned long)currentTimeoutS(now),
    lampName(lamp),
    (unsigned long)activationCount, energyS,
    occupied ? "true" : "false", distanceCm, modeName());
}

bool mqttPublish(const char* m) {
  if (!mqtt || !mqttUp) return false;
  int id = esp_mqtt_client_publish(mqtt, TB_TOPIC, m, 0, 1, 0);
  if (id < 0) return false;
  msgsSent++;
  return true;
}

void enqueue(const char* m) {
  if (qCount == BUF_N) { qTail = (qTail + 1) % BUF_N; qCount--; msgsDropped++; }
  strncpy(qbuf[qHead], m, MSG_LEN - 1);
  qbuf[qHead][MSG_LEN - 1] = 0;
  qHead = (qHead + 1) % BUF_N;
  qCount++;
}

void sendTelemetry(uint32_t now) {
  char vals[420];
  buildValues(vals, sizeof(vals), now);
  motionLatched = false;
  msgsGenerated++;
#if ENABLE_CLOUD
  char msg[MSG_LEN];
  if (timeValid()) snprintf(msg, sizeof(msg), "{\"ts\":%lld,\"values\":%s}", epochMs(), vals);
  else             snprintf(msg, sizeof(msg), "%s", vals);
  if (qCount == 0 && mqttPublish(msg)) return;
  if (timeValid()) enqueue(msg);            // offline: simpan dengan timestamp
  else msgsDropped++;                       // tanpa jam valid: tidak bisa diantre
#endif
}

#if ENABLE_CLOUD
static void mqttEvent(void* args, esp_event_base_t base, int32_t id, void* data) {
  esp_mqtt_event_handle_t ev = (esp_mqtt_event_handle_t)data;
  switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:    mqttUp = true;  Serial.println("# MQTT terhubung (TLS 8883)"); break;
    case MQTT_EVENT_DISCONNECTED: mqttUp = false; Serial.println("# MQTT terputus"); break;
    case MQTT_EVENT_ERROR:
      if (ev && ev->error_handle)
        Serial.printf("# MQTT error: tls=0x%x\n", (unsigned)ev->error_handle->esp_tls_last_esp_err);
      break;
    default: break;
  }
}

void startMqtt() {
  esp_mqtt_client_config_t cfg = {};
  cfg.broker.address.uri               = "mqtts://" TB_HOST ":8883";
  cfg.broker.verification.certificate  = TB_CA_CERT;   // verifikasi CA, bukan "insecure"
  cfg.credentials.username             = TB_TOKEN;     // access token unik perangkat
  cfg.session.keepalive                = 30;
  cfg.network.reconnect_timeout_ms     = 5000;
  cfg.network.timeout_ms               = 10000;
  mqtt = esp_mqtt_client_init(&cfg);
  esp_mqtt_client_register_event(mqtt, (esp_mqtt_event_id_t)ESP_EVENT_ANY_ID, mqttEvent, nullptr);
  esp_mqtt_client_start(mqtt);
  Serial.println("# MQTT dimulai");
}

void cloudLoop(uint32_t now) {
  if (!mqttStarted && WiFi.status() == WL_CONNECTED) {
    if (wifiUpSince == 0) { wifiUpSince = now; Serial.print("# Wi-Fi IP "); Serial.println(WiFi.localIP()); }
    if (timeValid() || now - wifiUpSince > 20000) { startMqtt(); mqttStarted = true; }
  }
  for (uint8_t i = 0; i < 5 && qCount > 0 && mqttUp; i++) {   // kirim antrean offline
    if (!mqttPublish(qbuf[qTail])) break;
    qTail = (qTail + 1) % BUF_N;
    qCount--;
  }
}
#endif

// ---------------- Serial ----------------
void printStatus(uint32_t now) {
  uint32_t upS = (now - countersResetMs) / 1000;
  Serial.printf("# mode=%s lamp=%s duty=%.1f%% ambient=%d timeout=%lus rate=%.2f/min\n",
    modeName(), lampName(lamp), dutyNow * 100.0f / DUTY_MAX, (int)ambient,
    (unsigned long)currentTimeoutS(now), motionRate(now));
  Serial.printf("# energy_proxy_s=%.1f activation=%lu\n", energyS, (unsigned long)activationCount);
  Serial.printf("# pesan edge=%lu terkirim=%lu dibuang=%lu antre=%u | pembanding naif 1 Hz=%lu\n",
    (unsigned long)msgsGenerated, (unsigned long)msgsSent, (unsigned long)msgsDropped,
    qCount, (unsigned long)upS);
}

void handleSerial(uint32_t now) {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == 'a') { mode = MODE_ADAPTIVE; Serial.println("# mode -> adaptive"); publishNow = true; }
    else if (c == 'b') { mode = MODE_BASELINE; Serial.println("# mode -> baseline"); publishNow = true; }
    else if (c == 'r') {
      energyS = 0; activationCount = 0; msgsGenerated = msgsSent = msgsDropped = 0;
      countersResetMs = now; Serial.println("# counter direset");
    }
    else if (c == 's') printStatus(now);
  }
}

// =====================================================================
void setup() {
  Serial.begin(115200);
  delay(1500);

  sensorsBegin();

  controlBegin();

  Serial.println();
  Serial.println("# SMART LIGHTING ESP32-S3");
  Serial.printf("# cloud=%d ultrasonic=%d\n", ENABLE_CLOUD, ENABLE_ULTRASONIC);
  Serial.println("# PIR warm-up 60 s, jangan bergerak di depan sensor");

#if ENABLE_CLOUD
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  configTime(0, 0, "pool.ntp.org", "time.google.com");   // UTC untuk timestamp ThingsBoard
#endif

  Serial.println("ms,mode,light_adc,ambient,pir,motion_rate,timeout_s,lamp,duty_pct,"
                 "dist_cm,presence,energy_s,mqtt,queue");
  energyBegin(millis());
}

void loop() {
  uint32_t now = millis();

  energyUpdate(now);

  handleSerial(now);

  // PIR: RISE = gerakan baru
  bool trigger = pirRisingEdge(now);
  if (trigger) onMotion(now);

#if ENABLE_ULTRASONIC
  // Penahan: orang diam tetap dianggap ada (hanya mode adaptif, tidak menyalakan dari OFF)
  if (updateUltrasonic(now) && occupied) onPresence(now);
#endif

  // Ambien hanya diperbarui saat lampu mati dan LDR sudah stabil
  updateLdr(now, ambientUpdateAllowed(now));

  control(now, trigger);
  rampDuty(now);

  // Telemetri: periodik + berbasis kejadian
  if (publishNow || now - lastTeleMs >= TELE_MS) {
    publishNow = false;
    lastTeleMs = now;
    sendTelemetry(now);
  }

#if ENABLE_CLOUD
  cloudLoop(now);
#endif

  if (now - lastLogMs >= LOG_MS) {
    lastLogMs = now;
    Serial.printf("%lu,%s,%d,%d,%d,%.2f,%lu,%s,%.1f,%.1f,%d,%.1f,%d,%u\n",
      (unsigned long)now, modeName(), lightAdc, (int)ambient, pirLevel, motionRate(now),
      (unsigned long)currentTimeoutS(now), lampName(lamp), dutyNow * 100.0f / DUTY_MAX,
      distanceCm, occupied ? 1 : 0, energyS,
      mqttUp ? 1 : 0, qCount);
  }

  delay(2);
}
