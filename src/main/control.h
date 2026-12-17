// Keputusan lampu: motion_rate, timeout, kecerahan, state OFF/ON/DIM, mode, proxy energi.
#pragma once
#include "config.h"

enum Mode { MODE_ADAPTIVE, MODE_BASELINE };
enum Lamp { LAMP_OFF, LAMP_ON, LAMP_DIM };

extern Mode     mode;
extern Lamp     lamp;
extern bool     distDimEnabled;  // true = redup berdasarkan jarak + LDR; false = normal (LDR saja)
extern uint32_t dutyNow;
extern uint32_t activationCount;
extern double   energyS;         // proxy energi = sum(duty/duty_max * dt) dalam detik
extern bool     motionLatched;   // ada gerakan sejak telemetri terakhir
extern bool     publishNow;      // ada kejadian yang harus segera dikirim

const char* lampName(Lamp l);
const char* modeName();

void     controlBegin();                          // pasang PWM LED
void     energyBegin(uint32_t now);
void     energyUpdate(uint32_t now);
void     onMotion(uint32_t now);
void     onPresence(uint32_t now);                // menahan timeout, tidak menyalakan lampu
bool     ambientUpdateAllowed(uint32_t now);
float    motionRate(uint32_t now);
uint32_t currentTimeoutS(uint32_t now);
void     control(uint32_t now, bool trigger);
void     rampDuty(uint32_t now);
