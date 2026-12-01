#include "sensors.h"

int   lightAdc   = 0;
float ambient    = 0;
int   pirLevel   = LOW;
float distanceCm = -1;
bool  occupied   = false;

static uint8_t  hitStreak = 0, missStreak = 0;
static uint32_t lastUsMs = 0, lastSampleMs = 0;

static int readLdr() {
  uint32_t sum = 0;
  for (uint8_t i = 0; i < 8; i++) { sum += analogRead(PIN_LDR); delayMicroseconds(100); }
  return (int)(sum / 8);
}

static float readDistanceCm() {
  digitalWrite(PIN_TRIG, LOW);  delayMicroseconds(2);
  digitalWrite(PIN_TRIG, HIGH); delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);
  unsigned long us = pulseIn(PIN_ECHO, HIGH, US_TIMEOUT_US);
  if (us == 0) return -1;
  return us / 58.0f;
}

void sensorsBegin() {
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_LDR, ADC_11db);
  pinMode(PIN_PIR, INPUT_PULLDOWN);
  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  digitalWrite(PIN_TRIG, LOW);

  lightAdc = readLdr();
  ambient  = lightAdc;
}

bool pirRisingEdge(uint32_t now) {
  int p = digitalRead(PIN_PIR);
  bool rise = (p == HIGH && pirLevel == LOW && now >= PIR_WARMUP_MS);
  pirLevel = p;
  return rise;
}

bool updateUltrasonic(uint32_t now) {
  if (now - lastUsMs < US_PERIOD_MS) return false;
  lastUsMs = now;
  distanceCm = readDistanceCm();
  bool inRange = distanceCm > 0 && distanceCm >= PRES_MIN_CM && distanceCm <= PRES_MAX_CM;
  if (inRange) { if (hitStreak < 255) hitStreak++; missStreak = 0; }
  else         { if (missStreak < 255) missStreak++; hitStreak = 0; }
  if (hitStreak >= US_HIT_N)   occupied = true;
  if (missStreak >= US_MISS_N) occupied = false;
  return true;
}

void updateLdr(uint32_t now, bool updateAmbient) {
  if (now - lastSampleMs < SAMPLE_MS) return;
  lastSampleMs = now;
  lightAdc = readLdr();
  if (updateAmbient) ambient = ambient * 0.8f + lightAdc * 0.2f;
}
