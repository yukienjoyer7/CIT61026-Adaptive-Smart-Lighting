// Payload telemetri, log CSV, status, dan counter pesan.
#pragma once
#include "config.h"

void telemetryUpdate(uint32_t now);        // periodik + berbasis kejadian
void logHeader();
void logUpdate(uint32_t now);
void printStatus(uint32_t now);
void resetCounters(uint32_t now);
