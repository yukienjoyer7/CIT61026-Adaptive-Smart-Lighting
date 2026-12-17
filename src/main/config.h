// Saklar fitur, pin, dan semua konstanta (termasuk yang masih [KALIBRASI]).
#pragma once
#include <Arduino.h>

// ---------------- Saklar fitur ----------------
#define ENABLE_CLOUD 1   // 0 = Edge/offline murni (Tahap 4-6). 1 = kirim ke ThingsBoard (Tahap 7+)

// ---------------- Pin ----------------
const uint8_t PIN_LDR  = 4;   // ADC1, aman dipakai bersama Wi-Fi
const uint8_t PIN_LED  = 6;
const uint8_t PIN_TRIG = 7;
const uint8_t PIN_ECHO = 15;

// ---------------- PWM LED ----------------
const uint32_t PWM_FREQ_HZ  = 5000;
const uint8_t  PWM_RES      = 10;
const uint32_t DUTY_MAX     = (1UL << PWM_RES) - 1;  // 1023
const uint32_t RAMP_STEP_MS = 10;                    // transisi cepat & halus +-0,25 s

// ---------------- Cahaya ambien (ADC mentah 0-4095) ----------------
const int      AMB_DARK      = 200;    // [KALIBRASI] gelap terbaca ~130-215
const int      AMB_BRIGHT    = 3250;   // [KALIBRASI] lampu ruangan terukur ~3200-3250
const int      AMB_ON_MAX    = 2500;   // [KALIBRASI] di atas ini ruangan cukup terang -> lampu tidak dinyalakan
const int      AMB_OFF_MIN   = 2900;   // [KALIBRASI] histeresis: di atas ini saat menyala -> lampu otomatis mati
const uint32_t BRIGHT_OFF_MS = 1000;   // ruangan terang terus selama 1 s -> lampu langsung mati
const float    DUTY_MIN_FRAC = 0.10f;  // kecerahan minimum (dipetakan gamma 2.5 agar redup terlihat jelas)
const float    DUTY_MAX_FRAC = 1.00f;  // kecerahan maksimum saat gelap & dekat
const float    DIM_FRAC      = 0.08f;  // kecerahan sangat redup saat "meredup sebelum mati"

// ---------------- Adaptive timeout ----------------
const uint32_t RATE_WINDOW_MS     = 300000;  // motion_rate dihitung dari 5 menit terakhir
const uint32_t T_MIN_S            = 3;       // timeout minimum (3 s ON + 2 s DIM = 5 s total)
const uint32_t T_MAX_S            = 5;       // timeout maksimum adaptif (5 s ON + 2 s DIM)
const float    T_PER_RATE_S       = 1.0f;    // tambahan timeout per 1 aktivitas/menit
const uint32_t DIM_GRACE_S        = 2;       // lama meredup sebelum mati (2 s)
const uint32_t BASELINE_TIMEOUT_S = 15;      // baseline: ON/OFF timeout tetap 15 s

// ---------------- HC-SR04 (sensor kehadiran & aktivitas utama) ----------------
const uint32_t US_PERIOD_MS    = 80;     // ~12,5 Hz (cepat dan aman dari gema sisa)
const uint32_t US_TIMEOUT_US   = 15000;  // ~2,5 m
const float    PRES_MIN_CM     = 5.0f;   // jarak terdekat valid (mendukung demo tangan dekat)
const float    DIST_BRIGHT_CM  = 10.0f;  // jarak kecerahan 100% saat mode distance dimming aktif
const float    PRES_MAX_CM     = 80.0f;  // harus LEBIH DEKAT dari sandaran kursi kosong
const uint8_t  US_HIT_N        = 4;      // 4 bacaan berturut-turut (~0,32 s) = ada orang (tolak glitch 1-ping)
const uint8_t  US_MISS_N       = 6;      // 6 bacaan (~0,48 s) kosong = tidak ada orang
const float    US_MOVE_CM      = 5.0f;   // perubahan jarak >= 5 cm saat duduk dihitung aktivitas
const uint32_t ACT_COOLDOWN_MS = 5000;   // jarak minimum antar pencatatan aktivitas (5 s)

// ---------------- Telemetri / log ----------------
const uint32_t SAMPLE_MS = 25;
const uint32_t LOG_MS    = 1000;
const uint32_t TELE_MS   = 1000;    // 1 s untuk demo live (produksi: 10000 ms + event-driven)
const char* const TB_TOPIC = "v1/devices/me/telemetry";

// ---------------- Antrean offline ----------------
const uint8_t BUF_N   = 60;    // antrean telemetri saat offline
const size_t  MSG_LEN = 512;
