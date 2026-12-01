// Pembacaan LDR, PIR, dan HC-SR04.
#pragma once
#include "config.h"

extern int   lightAdc;     // bacaan LDR terakhir
extern float ambient;      // perkiraan cahaya ruangan (hanya diperbarui saat lampu mati)
extern int   pirLevel;     // level PIR terakhir
extern float distanceCm;   // -1 = tidak ada pantulan
extern bool  occupied;     // true = ada orang dalam rentang jarak

void sensorsBegin();
bool pirRisingEdge(uint32_t now);                   // true = gerakan baru (setelah warm-up)
bool updateUltrasonic(uint32_t now);                // true = ada bacaan baru
void updateLdr(uint32_t now, bool updateAmbient);
