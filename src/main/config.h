// Saklar fitur, pin, dan semua konstanta (termasuk yang masih [KALIBRASI]).
#pragma once
#include <Arduino.h>

// ---------------- Saklar fitur ----------------
#define ENABLE_CLOUD      0   // 0 = Edge/offline murni (Tahap 4-6). 1 = kirim ke ThingsBoard (Tahap 7+)
#define ENABLE_ULTRASONIC 1   // 0 = hanya PIR. 1 = PIR + HC-SR04 sebagai penahan "masih duduk"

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

// ---------------- Cahaya ambien (ADC mentah 0-4095) ----------------
const int   AMB_DARK      = 200;    // [KALIBRASI Tahap 4] Tahap 1: gelap terbaca ~130-215
const int   AMB_BRIGHT    = 3300;   // [KALIBRASI Tahap 4] Tahap 1: lampu ruangan ~3300
const int   AMB_ON_MAX    = 3000;   // [KALIBRASI Tahap 4] di atas ini ruangan cukup terang -> lampu tidak dinyalakan
const float DUTY_MIN_FRAC = 0.20f;  // kecerahan minimum saat ruangan agak terang
const float DUTY_MAX_FRAC = 1.00f;  // kecerahan maksimum saat gelap
const float DIM_FRAC      = 0.20f;  // kecerahan saat "meredup sebelum mati"
const uint32_t AMB_SETTLE_MS = 3000;   // [KALIBRASI Tahap 4] tunggu LDR stabil setelah lampu mati (Tahap 1: turun ~3 s)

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

// ---------------- Telemetri / log ----------------
const uint32_t SAMPLE_MS = 50;
const uint32_t LOG_MS    = 1000;
const uint32_t TELE_MS   = 10000;   // periodik 10 s + kirim saat ada kejadian
const char* const TB_TOPIC = "v1/devices/me/telemetry";

// ---------------- Antrean offline ----------------
const uint8_t BUF_N   = 60;    // antrean telemetri saat offline
const size_t  MSG_LEN = 512;
