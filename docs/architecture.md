# Arsitektur

Lampu meja hemat energi (LED merah sebagai pengganti). Semua keputusan lampu diambil di ESP32-S3 (Edge). Cloud hanya mengamati, sehingga lampu tetap bekerja saat Wi-Fi putus.

## Aliran data

```mermaid
flowchart LR
  PIR -->|gerakan| C[Kontrol lampu<br/>OFF / ON / DIM]
  US[HC-SR04] -->|kehadiran| C
  LDR -->|ambien, saat lampu mati| C
  C -->|PWM| LED
  C --> T[Telemetri]
  T --> Q[Antrean offline]
  Q -->|MQTT TLS 8883| TB[ThingsBoard]
```

## Modul firmware (`src/main/`)

| File | Tugas |
|---|---|
| `main.ino` | `setup()`, `loop()`, perintah Serial, urutan pemanggilan modul |
| `config.h` | saklar fitur, pin, semua konstanta kalibrasi |
| `sensors.h/.cpp` | LDR, PIR (warm-up), HC-SR04 |
| `control.h/.cpp` | `motion_rate`, timeout, kecerahan, state lampu, mode, proxy energi |
| `telemetry.h/.cpp` | payload JSON, log CSV, status, counter pesan |
| `cloud.h/.cpp` | Wi-Fi, NTP, MQTT TLS, antrean offline; satu-satunya yang membaca `secrets.h` |

`loop()` bersifat non-blocking tanpa task FreeRTOS buatan sendiri (kecuali pembacaan HC-SR04, lihat di bawah).

## ThingsBoard (rencana, Tahap 7-10)

Satu device dengan access token sendiri, satu dashboard, dan satu user Customer. Tanpa Node-RED dan tanpa alarm. Tidak ada kendali lampu jarak jauh.

## Keterbatasan

- **Ambien dibekukan selama lampu menyala** karena LDR berada di sebelah LED. Perubahan cahaya ruangan saat itu tidak terdeteksi.
- **Antrean offline di RAM**, maksimum 60 pesan (paling lama sekitar 10 menit, kurang bila banyak kejadian). Hilang saat reboot.
- **`pulseIn` HC-SR04 memblokir** `loop()` sampai 25 ms. Dampaknya belum diuji.
