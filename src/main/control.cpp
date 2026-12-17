#include "control.h"
#include "sensors.h"
#include <math.h>

Mode     mode = MODE_ADAPTIVE;
Lamp     lamp = LAMP_OFF;
bool     distDimEnabled = true;
uint32_t dutyNow = 0;
uint32_t activationCount = 0;
double   energyS = 0;
bool     motionLatched = false;
bool     publishNow = false;

static uint32_t dutyTarget = 0;
static uint32_t lastActivityMs = 0, dimStartMs = 0, lastOffMs = 0, lastRampMs = 0, lastLoopMs = 0;
static uint32_t brightSinceMs = 0;

static const uint8_t RISE_BUF = 64;
static uint32_t riseTimes[RISE_BUF];
static uint8_t  riseHead = 0, riseCount = 0;

const char* lampName(Lamp l) { return l == LAMP_ON ? "ON" : (l == LAMP_DIM ? "DIM" : "OFF"); }
const char* modeName()       { return mode == MODE_ADAPTIVE ? "adaptive" : "baseline"; }

static void recordRise(uint32_t now) {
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

static uint32_t computeDuty(float amb, float dist) {          // makin gelap (& makin dekat) -> makin terang
  float ambFactor = (AMB_BRIGHT - amb) / (float)(AMB_BRIGHT - AMB_DARK);
  ambFactor = constrain(ambFactor, 0.0f, 1.0f);
  float level = ambFactor;
  if (distDimEnabled && dist > 0.0f) {
    float distFactor = (PRES_MAX_CM - dist) / (PRES_MAX_CM - DIST_BRIGHT_CM);
    distFactor = constrain(distFactor, 0.0f, 1.0f);
    level = ambFactor * distFactor;
  }
  float frac = DUTY_MIN_FRAC + level * (DUTY_MAX_FRAC - DUTY_MIN_FRAC);
  return (uint32_t)(frac * DUTY_MAX + 0.5f);
}

// ---------------- Lampu ----------------
static void lampOn(uint32_t now) {
  lamp = LAMP_ON;
  activationCount++;
  publishNow = true;
}

static void lampOff(uint32_t now) {
  lamp = LAMP_OFF;
  dutyTarget = 0;
  lastOffMs = now;
  publishNow = true;
}

void control(uint32_t now, bool present) {
  uint32_t timeoutS = currentTimeoutS(now);

  if (mode == MODE_ADAPTIVE && lamp != LAMP_OFF) {
    if (ambient >= AMB_OFF_MIN) {
      if (brightSinceMs == 0) brightSinceMs = now;
      else if (now - brightSinceMs >= BRIGHT_OFF_MS) {
        brightSinceMs = 0;
        lampOff(now);
        return;
      }
    } else {
      brightSinceMs = 0;
    }
  } else {
    brightSinceMs = 0;
  }

  switch (lamp) {
    case LAMP_OFF:
      if (present && (mode == MODE_BASELINE || ambient <= AMB_ON_MAX)) {
        lastActivityMs = now;
        lampOn(now);
      }
      break;
    case LAMP_ON:
      dutyTarget = (mode == MODE_BASELINE) ? DUTY_MAX : computeDuty(ambient, distSmooth);
      if (now - lastActivityMs >= timeoutS * 1000UL) {
        if (mode == MODE_ADAPTIVE) { lamp = LAMP_DIM; dimStartMs = now; publishNow = true; }
        else lampOff(now);
      }
      break;
    case LAMP_DIM:
      dutyTarget = (uint32_t)(DIM_FRAC * DUTY_MAX);
      if (present || (int32_t)(lastActivityMs - dimStartMs) > 0) { lamp = LAMP_ON; publishNow = true; }
      else if (now - dimStartMs >= DIM_GRACE_S * 1000UL) lampOff(now);
      break;
  }
}

static uint32_t gammaPwm(uint32_t linearDuty) {
  if (linearDuty == 0) return 0;
  float norm = linearDuty / (float)DUTY_MAX;
  uint32_t out = (uint32_t)(powf(norm, 2.5f) * DUTY_MAX + 0.5f);
  return out < 2 ? 2 : out;
}

void rampDuty(uint32_t now) {
  if (now - lastRampMs < RAMP_STEP_MS) return;
  lastRampMs = now;
  const uint32_t step = DUTY_MAX / 25;
  if (dutyNow < dutyTarget)      dutyNow = min(dutyTarget, dutyNow + step);
  else if (dutyNow > dutyTarget) dutyNow = (dutyNow - dutyTarget > step) ? dutyNow - step : dutyTarget;
  else return;
  ledcWrite(PIN_LED, gammaPwm(dutyNow));
}

void controlBegin() {
  if (!ledcAttach(PIN_LED, PWM_FREQ_HZ, PWM_RES)) Serial.println("# GAGAL ledcAttach");
  ledcWrite(PIN_LED, 0);
}

void energyBegin(uint32_t now) { lastLoopMs = now; }

void energyUpdate(uint32_t now) {
  energyS += (dutyNow / (double)DUTY_MAX) * ((now - lastLoopMs) / 1000.0);
  lastLoopMs = now;
}

void onMotion(uint32_t now) {
  recordRise(now);
  motionLatched = true;
  lastActivityMs = now;
}

void onPresence(uint32_t now) {
  if (lamp != LAMP_OFF) lastActivityMs = now;
}

bool ambientUpdateAllowed(uint32_t now) {
  (void)now;
  return true;
}
