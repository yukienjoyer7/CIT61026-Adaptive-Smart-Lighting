// Wi-Fi, NTP, MQTT TLS, dan antrean offline.
#pragma once
#include "config.h"

extern volatile bool mqttUp;
extern uint8_t  qCount;                  // pesan yang masih antre
extern uint32_t msgsSent, msgsDropped;

#if ENABLE_CLOUD
void cloudBegin();
void cloudLoop(uint32_t now);
void cloudSend(const char* values);      // kirim, atau antre bila offline
#endif
