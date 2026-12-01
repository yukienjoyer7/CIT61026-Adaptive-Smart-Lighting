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

// ---------------- Saklar fitur ----------------
#define ENABLE_CLOUD      0   // 0 = Edge/offline murni (Tahap 4-6). 1 = kirim ke ThingsBoard (Tahap 7+)
#define ENABLE_ULTRASONIC 1   // 0 = hanya PIR. 1 = PIR + HC-SR04 sebagai penahan "masih duduk"

#if ENABLE_CLOUD
#include "secrets.h"          // WIFI_SSID, WIFI_PASS, TB_HOST, TB_TOKEN, TB_CA_CERT (jangan di-commit)
#endif

// ---------------- Pin ----------------
const uint8_t PIN_LDR  = 4;   // ADC1, aman dipakai bersama Wi-Fi
const uint8_t PIN_PIR  = 5;
const uint8_t PIN_LED  = 6;
const uint8_t PIN_TRIG = 7;
const uint8_t PIN_ECHO = 15;

// ---------------- PWM LED ----------------
const uint32_t PWM_FREQ_HZ = 5000;
const uint8_t  PWM_RES     = 10;
const uint32_t DUTY_MAX    = (1UL << PWM_RES) - 1;   // 1023
const uint32_t RAMP_STEP_MS = 20;                    // transisi halus +-0,5 s
const uint32_t RAMP_TIME_MS = 25 * RAMP_STEP_MS;

// ---------------- Cahaya ambien (ADC mentah 0-4095) ----------------
const int   AMB_DARK      = 200;    // [KALIBRASI Tahap 4] Tahap 1: gelap terbaca ~130-215
const int   AMB_BRIGHT    = 3300;   // [KALIBRASI Tahap 4] Tahap 1: lampu ruangan ~3300
const int   AMB_ON_MAX    = 3000;   // [KALIBRASI Tahap 4] di atas ini ruangan cukup terang -> lampu tidak dinyalakan
const float DUTY_MIN_FRAC = 0.20f;  // kecerahan minimum saat ruangan agak terang
const float DUTY_MAX_FRAC = 1.00f;  // kecerahan maksimum saat gelap
const float DIM_FRAC      = 0.20f;  // kecerahan saat "meredup sebelum mati"

// ---------------- Adaptive timeout ----------------
const uint32_t PIR_WARMUP_MS      = 60000;   // abaikan PIR 60 s pertama
const uint32_t RATE_WINDOW_MS     = 300000;  // motion_rate dihitung dari 5 menit terakhir
const uint32_t T_MIN_S            = 30;      // [sesuaikan laporan] timeout minimum
const uint32_t T_MAX_S            = 300;     // [sesuaikan laporan] timeout maksimum
const float    T_PER_RATE_S       = 30.0f;   // tambahan timeout per 1 gerakan/menit
const uint32_t DIM_GRACE_S        = 10;      // lama meredup sebelum mati
const uint32_t BASELINE_TIMEOUT_S = 60;      // baseline: ON/OFF timeout tetap 60 s

// ---------------- HC-SR04 ----------------
const uint32_t US_PERIOD_MS   = 250;
const uint32_t US_TIMEOUT_US  = 25000;   // ~4 m
const float    PRES_MIN_CM    = 20.0f;   // [KALIBRASI Tahap 2b] jarak terdekat badan orang duduk
const float    PRES_MAX_CM    = 80.0f;   // [KALIBRASI Tahap 2b] harus LEBIH DEKAT dari sandaran kursi kosong
const uint8_t  US_HIT_N       = 2;       // 2 bacaan berturut-turut = ada orang
const uint8_t  US_MISS_N      = 8;       // 8 bacaan (2 s) berturut-turut kosong = tidak ada

// ---------------- Optical feedback (deteksi anomali) ----------------
const uint32_t OPT_SETTLE_MS      = 3000; // [KALIBRASI Tahap 5] waktu stabil LDR (Tahap 1: turun ~3 s)
const int      OPT_MIN_DELTA_FULL = 0;    // [KALIBRASI Tahap 5] kenaikan ADC minimum saat duty 100%.
                                          // 0 = belum dikalibrasi -> deteksi anomali NONAKTIF
const uint8_t  OPT_FAIL_N         = 2;    // gagal 2 aktivasi berturut-turut -> dugaan anomali
const int      ADC_SAT            = 3900; // ambien di atas ini: LDR jenuh, cek dilewati

// ---------------- Telemetri / log ----------------
const uint32_t SAMPLE_MS = 50;
const uint32_t LOG_MS    = 1000;
const uint32_t TELE_MS   = 10000;   // periodik 10 s + kirim saat ada kejadian
const char*    TB_TOPIC  = "v1/devices/me/telemetry";

// =====================================================================
enum Mode { MODE_ADAPTIVE, MODE_BASELINE };
enum Lamp { LAMP_OFF, LAMP_ON, LAMP_DIM };

Mode mode = MODE_ADAPTIVE;
Lamp lamp = LAMP_OFF;

int      lightAdc = 0;
float    ambient  = 0;
uint32_t dutyNow = 0, dutyTarget = 0;
uint32_t lastActivityMs = 0, dimStartMs = 0, lastOffMs = 0;
uint32_t lastRampMs = 0, lastSampleMs = 0, lastLogMs = 0, lastTeleMs = 0, lastUsMs = 0, lastLoopMs = 0;
uint32_t activationCount = 0;
double   energyS = 0;              // proxy energi = sum(duty/duty_max * dt) dalam detik
bool     publishNow = false;

int      pirLast = LOW;
bool     motionLatched = false;
const uint8_t RISE_BUF = 64;
uint32_t riseTimes[RISE_BUF];
uint8_t  riseHead = 0, riseCount = 0;

float    distanceCm = -1;
bool     occupied = false;
uint8_t  hitStreak = 0, missStreak = 0;

bool     optPending = false;
uint32_t optStartMs = 0;
float    optRef = 0;
int      optResponse = 0;
uint8_t  optFails = 0;
bool     anomaly = false;

uint32_t msgsGenerated = 0, msgsSent = 0, msgsDropped = 0;
uint32_t countersResetMs = 0;

// ---------------- MQTT (esp-mqtt bawaan ESP-IDF, non-blocking) ----------------
esp_mqtt_client_handle_t mqtt = nullptr;
volatile bool mqttUp = false;
bool     mqttStarted = false;
uint32_t wifiUpSince = 0;

const uint8_t BUF_N   = 60;    // antrean telemetri saat offline
const size_t  MSG_LEN = 512;
char    qbuf[BUF_N][MSG_LEN];
uint8_t qHead = 0, qTail = 0, qCount = 0;

// =====================================================================
const char* lampName(Lamp l) { return l == LAMP_ON ? "ON" : (l == LAMP_DIM ? "DIM" : "OFF"); }
const char* modeName()       { return mode == MODE_ADAPTIVE ? "adaptive" : "baseline"; }

int readLdr() {
  uint32_t sum = 0;
  for (uint8_t i = 0; i < 8; i++) { sum += analogRead(PIN_LDR); delayMicroseconds(100); }
  return (int)(sum / 8);
}

void recordRise(uint32_t now) {
  riseTimes[riseHead] = now;
  riseHead = (riseHead + 1) % RISE_BUF;
  if (riseCount < RISE_BUF) riseCount++;
}

float motionRate(uint32_t now) {                       // gerakan per menit
  uint16_t n = 0;
  for (uint8_t i = 0; i < riseCount; i++)
    if (now - riseTimes[i] <= RATE_WINDOW_MS) n++;
  return n / (RATE_WINDOW_MS / 60000.0f);
}

uint32_t currentTimeoutS(uint32_t now) {
  if (mode == MODE_BASELINE) return BASELINE_TIMEOUT_S;
  float t = T_MIN_S + T_PER_RATE_S * motionRate(now);
  if (t > T_MAX_S) t = T_MAX_S;
  return (uint32_t)t;
}

uint32_t computeDuty(float amb) {                      // makin gelap -> makin terang
  float x = (AMB_BRIGHT - amb) / (float)(AMB_BRIGHT - AMB_DARK);
  x = constrain(x, 0.0f, 1.0f);
  float frac = DUTY_MIN_FRAC + x * (DUTY_MAX_FRAC - DUTY_MIN_FRAC);
  return (uint32_t)(frac * DUTY_MAX + 0.5f);
}

float readDistanceCm() {
  digitalWrite(PIN_TRIG, LOW);  delayMicroseconds(2);
  digitalWrite(PIN_TRIG, HIGH); delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);
  unsigned long us = pulseIn(PIN_ECHO, HIGH, US_TIMEOUT_US);
  if (us == 0) return -1;
  return us / 58.0f;
}

// ---------------- Lampu ----------------
void lampOn(uint32_t now) {
  lamp = LAMP_ON;
  activationCount++;
  optRef = ambient;              // acuan optik: cahaya sebelum lampu menyala
  optPending = true;
  optStartMs = now;
  publishNow = true;
}

void lampOff(uint32_t now) {
  lamp = LAMP_OFF;
  dutyTarget = 0;
  lastOffMs = now;
  optPending = false;
  publishNow = true;
}

void control(uint32_t now, bool trigger) {
  uint32_t timeoutS = currentTimeoutS(now);
  switch (lamp) {
    case LAMP_OFF:
      if (trigger && (mode == MODE_BASELINE || ambient <= AMB_ON_MAX)) {
        lastActivityMs = now;
        lampOn(now);
      }
      break;
    case LAMP_ON:
      dutyTarget = (mode == MODE_BASELINE) ? DUTY_MAX : computeDuty(ambient);
      if (now - lastActivityMs >= timeoutS * 1000UL) {
        if (mode == MODE_ADAPTIVE) { lamp = LAMP_DIM; dimStartMs = now; publishNow = true; }
        else lampOff(now);
      }
      break;
    case LAMP_DIM:
      dutyTarget = (uint32_t)(DIM_FRAC * DUTY_MAX);
      if ((int32_t)(lastActivityMs - dimStartMs) > 0) { lamp = LAMP_ON; publishNow = true; }
      else if (now - dimStartMs >= DIM_GRACE_S * 1000UL) lampOff(now);
      break;
  }
}

void rampDuty(uint32_t now) {
  if (now - lastRampMs < RAMP_STEP_MS) return;
  lastRampMs = now;
  const uint32_t step = DUTY_MAX / 25;
  if (dutyNow < dutyTarget)      dutyNow = min(dutyTarget, dutyNow + step);
  else if (dutyNow > dutyTarget) dutyNow = (dutyNow - dutyTarget > step) ? dutyNow - step : dutyTarget;
  else return;
  ledcWrite(PIN_LED, dutyNow);
}

void opticalCheck(uint32_t now) {
  if (!optPending || lamp == LAMP_OFF) return;
  if (now - optStartMs < OPT_SETTLE_MS + RAMP_TIME_MS) return;
  optPending = false;
  optResponse = lightAdc - (int)optRef;
  if (OPT_MIN_DELTA_FULL <= 0) return;      // belum dikalibrasi
  if (optRef >= ADC_SAT) return;            // ruangan terlalu terang, tidak bisa dinilai
  float frac = dutyNow / (float)DUTY_MAX;
  int need = (int)(OPT_MIN_DELTA_FULL * frac);
  bool prev = anomaly;
  if (optResponse < need) { if (optFails < 255) optFails++; }
  else optFails = 0;
  anomaly = (optFails >= OPT_FAIL_N);
  if (anomaly != prev) publishNow = true;
}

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
    "\"lamp_state\":\"%s\",\"optical_response\":%d,\"actuator_anomaly\":%s,"
    "\"activation_count\":%lu,\"energy_proxy_s\":%.1f,"
    "\"presence_detected\":%s,\"distance_cm\":%.1f,\"mode\":\"%s\"}",
    lightAdc, (int)ambient, motionLatched ? "true" : "false",
    motionRate(now), dutyNow * 100.0f / DUTY_MAX, (unsigned long)currentTimeoutS(now),
    lampName(lamp), optResponse, anomaly ? "true" : "false",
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
  Serial.printf("# energy_proxy_s=%.1f activation=%lu anomaly=%s opt_resp=%d opt_cal=%s\n",
    energyS, (unsigned long)activationCount, anomaly ? "YA" : "tidak", optResponse,
    OPT_MIN_DELTA_FULL > 0 ? "ya" : "BELUM");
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

  analogReadResolution(12);
  analogSetPinAttenuation(PIN_LDR, ADC_11db);
  pinMode(PIN_PIR, INPUT_PULLDOWN);
  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  digitalWrite(PIN_TRIG, LOW);

  if (!ledcAttach(PIN_LED, PWM_FREQ_HZ, PWM_RES)) Serial.println("# GAGAL ledcAttach");
  ledcWrite(PIN_LED, 0);

  lightAdc = readLdr();
  ambient  = lightAdc;

  Serial.println();
  Serial.println("# SMART LIGHTING ESP32-S3");
  Serial.printf("# cloud=%d ultrasonic=%d optical_cal=%s\n", ENABLE_CLOUD, ENABLE_ULTRASONIC,
                OPT_MIN_DELTA_FULL > 0 ? "ya" : "BELUM (deteksi anomali nonaktif)");
  Serial.println("# PIR warm-up 60 s, jangan bergerak di depan sensor");

#if ENABLE_CLOUD
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  configTime(0, 0, "pool.ntp.org", "time.google.com");   // UTC untuk timestamp ThingsBoard
#endif

  Serial.println("ms,mode,light_adc,ambient,pir,motion_rate,timeout_s,lamp,duty_pct,"
                 "dist_cm,presence,opt_resp,anomaly,energy_s,mqtt,queue");
  lastLoopMs = millis();
}

void loop() {
  uint32_t now = millis();

  // Proxy energi
  energyS += (dutyNow / (double)DUTY_MAX) * ((now - lastLoopMs) / 1000.0);
  lastLoopMs = now;

  handleSerial(now);

  // PIR: RISE = gerakan baru
  int p = digitalRead(PIN_PIR);
  bool trigger = false;
  if (p == HIGH && pirLast == LOW && now >= PIR_WARMUP_MS) {
    trigger = true;
    recordRise(now);
    motionLatched = true;
    lastActivityMs = now;
  }
  pirLast = p;

#if ENABLE_ULTRASONIC
  if (now - lastUsMs >= US_PERIOD_MS) {
    lastUsMs = now;
    distanceCm = readDistanceCm();
    bool inRange = distanceCm > 0 && distanceCm >= PRES_MIN_CM && distanceCm <= PRES_MAX_CM;
    if (inRange) { if (hitStreak < 255) hitStreak++; missStreak = 0; }
    else         { if (missStreak < 255) missStreak++; hitStreak = 0; }
    if (hitStreak >= US_HIT_N)   occupied = true;
    if (missStreak >= US_MISS_N) occupied = false;
    // Penahan: orang diam tetap dianggap ada (hanya mode adaptif, tidak menyalakan dari OFF)
    if (occupied && mode == MODE_ADAPTIVE && lamp != LAMP_OFF) lastActivityMs = now;
  }
#endif

  // LDR
  if (now - lastSampleMs >= SAMPLE_MS) {
    lastSampleMs = now;
    lightAdc = readLdr();
    // Ambien hanya diperbarui saat lampu mati dan LDR sudah stabil
    if (lamp == LAMP_OFF && now - lastOffMs >= OPT_SETTLE_MS)
      ambient = ambient * 0.8f + lightAdc * 0.2f;
  }

  control(now, trigger);
  rampDuty(now);
  opticalCheck(now);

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
    Serial.printf("%lu,%s,%d,%d,%d,%.2f,%lu,%s,%.1f,%.1f,%d,%d,%d,%.1f,%d,%u\n",
      (unsigned long)now, modeName(), lightAdc, (int)ambient, p, motionRate(now),
      (unsigned long)currentTimeoutS(now), lampName(lamp), dutyNow * 100.0f / DUTY_MAX,
      distanceCm, occupied ? 1 : 0, optResponse, anomaly ? 1 : 0, energyS,
      mqttUp ? 1 : 0, qCount);
  }

  delay(2);
}
