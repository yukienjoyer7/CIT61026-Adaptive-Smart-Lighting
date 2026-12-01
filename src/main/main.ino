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
#include "telemetry.h"
#include "cloud.h"
#include "control.h"
#include "sensors.h"

// ---------------- Serial ----------------
void handleSerial(uint32_t now) {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == 'a') { mode = MODE_ADAPTIVE; Serial.println("# mode -> adaptive"); publishNow = true; }
    else if (c == 'b') { mode = MODE_BASELINE; Serial.println("# mode -> baseline"); publishNow = true; }
    else if (c == 'r') {
      resetCounters(now); Serial.println("# counter direset");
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

  logHeader();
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

  telemetryUpdate(now);

#if ENABLE_CLOUD
  cloudLoop(now);
#endif

  logUpdate(now);

  delay(2);
}
