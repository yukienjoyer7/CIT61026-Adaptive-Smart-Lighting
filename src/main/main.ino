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
#include "config.h"
#include "cloud.h"
#include "control.h"
#include "sensors.h"

uint32_t lastLogMs = 0, lastTeleMs = 0;

uint32_t msgsGenerated = 0;
uint32_t countersResetMs = 0;

// =====================================================================
// ---------------- Telemetri ----------------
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

void sendTelemetry(uint32_t now) {
  char vals[420];
  buildValues(vals, sizeof(vals), now);
  motionLatched = false;
  msgsGenerated++;
#if ENABLE_CLOUD
  cloudSend(vals);
#endif
}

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
  cloudBegin();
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
