# CIT61026 - Adaptive Smart Lighting

**Sistem Pencahayaan Adaptif Berbasis Edge Computing dengan Optimasi Energi dan Deteksi Anomali Aktuator Menggunakan ESP32-S3**

Proyek akhir IoT.

## Konsep

- PWM adaptif untuk kecerahan LED.
- Adaptive timeout berdasarkan laju gerakan PIR (`motion_rate`).
- Optical feedback lewat LDR untuk dugaan anomali aktuator.
- HC-SR04 sebagai pelengkap PIR (penahan kehadiran).
- Kontrol lokal di Edge yang tetap berjalan saat offline.
- ThingsBoard Cloud lewat MQTT TLS (port 8883, CA diverifikasi), tanpa Node-RED.
- Baseline ON/OFF dengan timeout 60 s sebagai pembanding.

Fitur di atas adalah rancangan; status pengujiannya ada di tabel di bawah.

## Status

| Tahap | Status |
|---|---|
| 0. Board dan inventaris | Selesai |
| 1. LDR | Selesai |
| 2. PIR | Sebagian (tes lima skenario belum) |
| 2b. HC-SR04 | Belum |
| 3. LED PWM | Belum |
| 4. Integrasi kontrol lokal | Belum |
| 5. Optical feedback | Belum |
| 6. Edge/offline + perbandingan pesan | Belum |
| 7. ThingsBoard MQTT TLS | Belum |
| 8. Dashboard + alarm | Belum |
| 9. Time-series, baseline vs adaptif | Belum |
| 10. Keamanan | Belum |
| 11. Finalisasi | Belum |

> **Firmware `src/main/main.ino` belum di-compile dan belum diuji.** Konstanta bertanda `[KALIBRASI]` masih nilai awal, dan deteksi anomali nonaktif sampai Tahap 5.

## Perangkat keras

ESP32-S3-N16R8 (YD-ESP32-23 V1.3), LDR + resistor 10 kOhm, PIR HC-SR501, HC-SR04, LED + resistor 220/560 Ohm.

Wiring dan catatan daya: [docs/hardware.md](docs/hardware.md).

## Cara pakai

1. Arduino IDE 2.3.11, core **esp32 by Espressif Systems 4.0.0**.
2. Buka `src/main/main.ino`.
3. Board **ESP32S3 Dev Module**, Flash 16MB, PSRAM **OPI PSRAM**, USB CDC On Boot **Disabled**.
4. Upload, lalu buka Serial Monitor pada 115200 baud.

Perintah Serial: `a` adaptif, `b` baseline, `r` reset counter, `s` status.

Bawaan `ENABLE_CLOUD` = 0 (offline). Untuk cloud (Tahap 7), salin `src/main/secrets.h.example` menjadi `src/main/secrets.h`, isi, lalu set `ENABLE_CLOUD` = 1. `secrets.h` sudah masuk `.gitignore`.

## Struktur

```
src/main/    firmware dan template secrets
docs/        dokumentasi
evidence/    bukti: hardware, serial-monitor, thingsboard, security, analysis
```
