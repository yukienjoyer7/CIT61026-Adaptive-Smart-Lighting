#include "telemetry.h"
#include "sensors.h"
#include "control.h"
#include "cloud.h"

static uint32_t msgsGenerated = 0, countersResetMs = 0, lastTeleMs = 0, lastLogMs = 0;

static void buildValues(char* buf, size_t n, uint32_t now) {
  snprintf(buf, n,
    "{\"light_adc\":%d,\"ambient_light_est\":%d,\"motion_detected\":%s,"
    "\"motion_rate\":%.2f,\"pwm_duty\":%.1f,\"adaptive_timeout_s\":%lu,"
    "\"lamp_state\":\"%s\","
    "\"activation_count\":%lu,\"energy_proxy_s\":%.1f,"
    "\"presence_detected\":%s,\"distance_cm\":%.1f,\"mode\":\"%s\","
    "\"distance_dimming\":%s}",
    lightAdc, (int)ambient, motionLatched ? "true" : "false",
    motionRate(now), dutyNow * 100.0f / DUTY_MAX, (unsigned long)currentTimeoutS(now),
    lampName(lamp),
    (unsigned long)activationCount, energyS,
    occupied ? "true" : "false", distanceCm, modeName(),
    distDimEnabled ? "true" : "false");
}

static void sendTelemetry(uint32_t now) {
  char vals[420];
  buildValues(vals, sizeof(vals), now);
  motionLatched = false;
  msgsGenerated++;
#if ENABLE_CLOUD
  cloudSend(vals);
#endif
}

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

void resetCounters(uint32_t now) {
  energyS = 0; activationCount = 0; msgsGenerated = msgsSent = msgsDropped = 0;
  countersResetMs = now;
}

void telemetryUpdate(uint32_t now) {
  if (publishNow || now - lastTeleMs >= TELE_MS) {
    publishNow = false;
    lastTeleMs = now;
    sendTelemetry(now);
  }
}

void logHeader() {
  Serial.println("ms,mode,light_adc,ambient,dist_cm,presence,motion_rate,timeout_s,lamp,duty_pct,"
                 "energy_s,mqtt,queue");
}

void logUpdate(uint32_t now) {
  if (now - lastLogMs < LOG_MS) return;
  lastLogMs = now;
  Serial.printf("%lu,%s,%d,%d,%.1f,%d,%.2f,%lu,%s,%.1f,%.1f,%d,%u\n",
    (unsigned long)now, modeName(), lightAdc, (int)ambient, distanceCm, occupied ? 1 : 0,
    motionRate(now), (unsigned long)currentTimeoutS(now), lampName(lamp),
    dutyNow * 100.0f / DUTY_MAX, energyS, mqttUp ? 1 : 0, qCount);
}
