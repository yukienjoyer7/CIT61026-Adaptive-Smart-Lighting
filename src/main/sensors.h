// Pembacaan LDR dan HC-SR04.
#pragma once
#include "config.h"

extern int   lightAdc;     // bacaan LDR terakhir
extern float ambient;      // perkiraan cahaya ruangan (EMA)
extern float distanceCm;   // -1 = tidak ada pantulan
extern float distSmooth;   // jarak terfilter EMA (cm) untuk dimming halus
extern bool  occupied;     // true = ada orang dalam rentang jarak

void sensorsBegin();
bool updateUltrasonic(uint32_t now, bool& activity);  // true = ada bacaan baru; activity = duduk baru / bergerak >= US_MOVE_CM
void updateLdr(uint32_t now, bool updateAmbient);
