#include "sensors.h"
#include <math.h>

int   lightAdc   = 0;
float ambient    = 0;
float distanceCm = -1;
float distSmooth = 40.0f;
bool  occupied   = false;

static uint8_t  hitStreak = 0, missStreak = 0;
static uint32_t lastUsMs = 0, lastSampleMs = 0, lastActMs = 0;
static float    lastMoveDistCm = -1;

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
  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  digitalWrite(PIN_TRIG, LOW);

  lightAdc = readLdr();
  ambient  = lightAdc;
}

bool updateUltrasonic(uint32_t now, bool& activity) {
  activity = false;
  if (now - lastUsMs < US_PERIOD_MS) return false;
  lastUsMs = now;

  bool prevOccupied = occupied;
  distanceCm = readDistanceCm();
  bool inRange = distanceCm > 0 && distanceCm >= PRES_MIN_CM && distanceCm <= PRES_MAX_CM;
  if (inRange) {
    distSmooth = (hitStreak == 0 && !occupied) ? distanceCm : (distSmooth * 0.7f + distanceCm * 0.3f);
    if (hitStreak < 255) hitStreak++;
    missStreak = 0;
  } else {
    if (missStreak < 255) missStreak++;
    hitStreak = 0;
  }
  if (hitStreak >= US_HIT_N)   occupied = true;
  if (missStreak >= US_MISS_N) occupied = false;

  bool canRecord = (lastActMs == 0 || now - lastActMs >= ACT_COOLDOWN_MS);
  if (occupied && !prevOccupied && canRecord) {
    activity = true;
    lastActMs = now;
    lastMoveDistCm = distanceCm;
  } else if (occupied && inRange && canRecord) {
    if (lastMoveDistCm < 0 || fabsf(distanceCm - lastMoveDistCm) >= US_MOVE_CM) {
      activity = true;
      lastActMs = now;
      lastMoveDistCm = distanceCm;
    }
  } else if (!occupied) {
    lastMoveDistCm = -1;
  }
  return true;
}

void updateLdr(uint32_t now, bool updateAmbient) {
  if (now - lastSampleMs < SAMPLE_MS) return;
  lastSampleMs = now;
  lightAdc = readLdr();
  if (updateAmbient) ambient = ambient * 0.5f + lightAdc * 0.5f;
}
